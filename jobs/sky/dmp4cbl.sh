# Does PureTD's DMP-to-cubeless curriculum help fern's cubeless 4L line?
# Both arms are 512,512,256,256 and continue for 12 L4 hours by the same
# sextet/Adam recipe.  The only experimental difference is their trunk:
#
#   arm  id      parent      start rules  continuation rules
#   dmp  mewhup  pzppkos1    dmp          cubeless
#   ctl  taznob  whmppis1    cubeless     cubeless
#
# The DMP parent is fern's deep4 DMP best; the control is deep4's cubeless
# 4L parent, not the 3L cubeless best.  That keeps the shape out of the
# contrast.  Both source nets are s1 because they are the selected parents;
# paired continuation seeds 2401 and 2402 isolate training noise.  The 3L
# cubeless best remains a separate line to pass when the results are judged.
#
# A DMP net may start a cubeless run (a simpler-to-later rules transition).
# Fresh Adam moments and a 10% warmup let the output adapt from win equity to
# cubeless equity.  The cosine ends at 90% of the planned twelve hours:
# 10.8 h * 4.07M sextet games/h = 43,956,000 games past each parent.
#
# Four 12-hour spot runs cost about $27.36 at $0.57/L4-hour before setup.
# Launch only if the current estimate, including setup, remains at or below
# the session's $30 budget; otherwise get the user's approval.
#
#   tools/sky/launch.sh jobs/sky/dmp4cbl.sh
EXP=dmp4cbl
HIDDEN=512,512,256,256
ALPHA=5e-5
THREADS=16
EVERY=500000
G=tools/sky/arm-gpu.yaml
T=set=schedule=cosine+set=schedule=end=0.1+set=slots=4096+set=batch=1024+set=optimizer=adam+set=gpu=learn+set=warmup=4395600

DMP=deep4/dmp-pzppko-wgrofls2-d9988-x-s1/run/84310609.net
CTL=deep4/cbl-whmppi-rqqydws1-d9988-x-s1/run/92490937.net
ARM_ID="dmp:mewhup ctl:taznob"
ARM_LABEL="dmp:DMP trunk ctl:cubeless 4L control"
ARM_PARENT="dmp:pzppkos1 ctl:whmppis1"
ARM_RULES="dmp:cubeless ctl:cubeless"
ARM_FROM_NET="dmp:$DMP ctl:$CTL"
ARM_TRAINING="dmp:$T ctl:$T"
ARM_YAML="dmp:$G ctl:$G"
ARM_EPISODES="dmp:128266609 ctl:136446937"
RUNS="
dmp-s1 2401 sextet:43200
ctl-s1 2401 sextet:43200
dmp-s2 2402 sextet:43200
ctl-s2 2402 sextet:43200
"
