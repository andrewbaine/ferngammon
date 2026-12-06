#!/usr/bin/env python3
"""A PureTD checkpoint (.pt) as the flat export fern reads (BGNV format 2),
with nothing but the standard library: no torch.

    python3 -I tools/puretd-export.py model.pt model.bin

The output is the format PureTD's own export_weights.py writes, so
either may make it; PureTD's C API reads these files. A .pt is a zip of a pickle and the tensors' raw bytes.
The pickle is read with an unpickler that builds nothing but tensors, dicts
and lists, so that a checkpoint cannot run code.
"""

import io
import os
import pickle
import struct
import sys
import zipfile
from array import array
from collections import OrderedDict

ACTIVATIONS = {"relu": 0, "sigmoid": 1, "tanh": 2, "leaky_relu": 3,
               "hardsigmoid": 4}
OUTPUT_MODES = {"probability": 0, "equity": 1, "prob5": 2}


class Tensor:
    def __init__(self, storage, offset, size, stride):
        self.storage, self.offset = storage, offset
        self.size, self.stride = tuple(size), tuple(stride)

    def floats(self):
        """The elements in row-major order, as an array of float32."""
        data = self.storage.floats()
        out = array("f")
        if not self.size:
            out.append(data[self.offset])
            return out

        def walk(dim, base):
            if dim == len(self.size) - 1:
                s = self.stride[dim]
                if s == 1:
                    out.extend(data[base:base + self.size[dim]])
                else:
                    out.extend(data[base + i * s]
                               for i in range(self.size[dim]))
                return
            for i in range(self.size[dim]):
                walk(dim + 1, base + i * self.stride[dim])

        walk(0, self.offset)
        return out


class Storage:
    def __init__(self, archive, prefix, key, dtype):
        self.archive, self.prefix = archive, prefix
        self.key, self.dtype = key, dtype
        self._floats = None

    def floats(self):
        if self.dtype != "FloatStorage":
            sys.exit(f"tensors of {self.dtype} are not supported, "
                     "only float32")
        if self._floats is None:
            raw = self.archive.read(f"{self.prefix}/data/{self.key}")
            a = array("f")
            a.frombytes(raw)
            if sys.byteorder != "little":
                a.byteswap()
            self._floats = a
        return self._floats


def rebuild_tensor(storage, offset, size, stride, *rest):
    return Tensor(storage, offset, size, stride)


class Unpickler(pickle.Unpickler):
    def __init__(self, data, archive, prefix):
        super().__init__(io.BytesIO(data))
        self.archive, self.prefix = archive, prefix

    def find_class(self, module, name):
        if (module, name) == ("collections", "OrderedDict"):
            return OrderedDict
        if (module, name) == ("torch._utils", "_rebuild_tensor_v2"):
            return rebuild_tensor
        if module == "torch" and name.endswith("Storage"):
            return name
        raise pickle.UnpicklingError(f"{module}.{name} is not allowed")

    def persistent_load(self, pid):
        kind, dtype, key, _location, _count = pid
        if kind != "storage":
            raise pickle.UnpicklingError(f"persistent id {kind!r}")
        return Storage(self.archive, self.prefix, key, dtype)


def load(path):
    archive = zipfile.ZipFile(path)
    pkl = [n for n in archive.namelist() if n.endswith("/data.pkl")]
    if len(pkl) != 1:
        sys.exit(f"{path} is not a torch checkpoint")
    prefix = pkl[0][: -len("/data.pkl")]
    return Unpickler(archive.read(pkl[0]), archive, prefix).load()


def export(ckpt, out):
    sd = ckpt["state_dict"]
    prob5 = ckpt.get("model_type") == "prob5"
    hidden = list(ckpt["hidden_sizes"])
    if prob5:
        linears = sorted({int(k.split(".")[1])
                          for k in sd if k.startswith("trunk.")})
        layers = [f"trunk.{i}" for i in linears] + ["head"]
        mode = "prob5"
    else:
        layers = [f"hidden_layers.{i}" for i in range(len(hidden))]
        layers.append("fc_output")
        mode = ckpt.get("output_mode", "probability")
    act = ckpt.get("activation", "relu").lower()
    name = ckpt.get("encoder_name", "perspective196")
    if act not in ACTIVATIONS or mode not in OUTPUT_MODES:
        sys.exit(f"activation {act} or output {mode} is not supported")
    if len(layers) != len(hidden) + 1:
        sys.exit("the layers do not match hidden_sizes")
    raw = name.encode("ascii")
    if not 0 < len(raw) < 64:
        sys.exit(f"encoder name {name!r} does not fit")
    tmp = out + ".tmp"
    with open(tmp, "wb") as f:
        f.write(b"BGNV")
        f.write(struct.pack("<i", 2))
        f.write(raw.ljust(64, b"\0"))
        f.write(struct.pack("<iiii", len(hidden), ckpt["input_size"],
                            ACTIVATIONS[act], OUTPUT_MODES[mode]))
        for h in hidden:
            f.write(struct.pack("<i", h))
        for layer in layers:
            for part in ("weight", "bias"):
                a = sd[f"{layer}.{part}"].floats()
                if sys.byteorder != "little":
                    a.byteswap()
                f.write(a.tobytes())
    os.replace(tmp, out)
    print(f"{out}: {name}, {mode}, {act}, {ckpt['input_size']} -> "
          f"{','.join(map(str, hidden))}")


def main():
    if len(sys.argv) != 3:
        sys.exit("usage: puretd-export.py <model.pt> <out.bin>")
    export(load(sys.argv[1]), sys.argv[2])


if __name__ == "__main__":
    main()
