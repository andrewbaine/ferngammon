/* The tesauro and tesauro+derived encodings. tesauro is speedy's
 * include/speedy/tesauro_encoder.hpp; tesauro+derived is ported from speedy's
 * include/speedy/tesauro_plus_derived.hpp, whose calculate_half_inputs is
 * itself a faithful port of gnubg-1.08.003 eval.c CalculateHalfInputs.
 * calculate_half_inputs below keeps that code as it is, names and all, so the
 * three can be read side by side; the rest is fern's. */
#include "tpd.h"

#include <string.h>

/* anPoint[n] is 1 once a point is held, 2 or more checkers: a block for
 * escapes. */
static const int kPoint[16] = {0, 0, 1, 1, 1, 1, 1, 1,
                               1, 1, 1, 1, 1, 1, 1, 1};

/* anEscapes and anEscapes1: of the 36 rolls, how many let a checker past the
 * 12 points whose blocks are the low bits of the index. gnubg's
 * ComputeTable0 and ComputeTable1, run once before main. */
static int kEscapes[0x1000], kEscapes1[0x1000];

__attribute__((constructor)) static void compute_tables(void) {
    for (int i = 0; i < 0x1000; i++) {
        int c = 0;
        for (int n0 = 0; n0 <= 5; n0++)
            for (int n1 = 0; n1 <= n0; n1++)
                if (!(i & (1 << (n0 + n1 + 1))) &&
                    !((i & (1 << n0)) && (i & (1 << n1))))
                    c += (n0 == n1) ? 1 : 2;
        kEscapes[i] = c;
    }
    kEscapes1[0] = 0;
    for (int i = 1; i < 0x1000; i++) {
        int c = 0, low = 0;
        while (!(i & (1 << low)))
            ++low;
        for (int n0 = 0; n0 <= 5; n0++)
            for (int n1 = 0; n1 <= n0; n1++)
                if ((n0 + n1 + 1 > low) && !(i & (1 << (n0 + n1 + 1))) &&
                    !((i & (1 << n0)) && (i & (1 << n1))))
                    c += (n0 == n1) ? 1 : 2;
        kEscapes1[i] = c;
    }
}

static int msb32(unsigned n) {
    return 31 - __builtin_clz(n);
}

/* Bit p: the side holds point p, as kPoint says. gnubg's Escapes builds the
 * window of blocks one point at a time on every call; here each side's
 * blocks are found once and the window is a shift, which gives the same
 * index. This is the one change to the code below. */
static unsigned held_points(const unsigned anBoard[25]) {
    unsigned held = 0;
    for (int p = 0; p < 25; p++)
        held |= (unsigned)kPoint[anBoard[p]] << p;
    return held;
}

/* The blocks on the n points below the bar, at most 12, as Escapes reads
 * them: bit i is point 24 - n + i. n is -1 when the opponent has nothing
 * left on the board, and then, as in gnubg's loop, the window is empty. */
static int window(unsigned held, int n) {
    if (n <= 0)
        return 0;
    int m = (n < 12) ? n : 12;
    return (int)((held >> (24 - n)) & ((1u << m) - 1));
}

static int escapes(unsigned held, int n) {
    return kEscapes[window(held, n)];
}

static int escapes1(unsigned held, int n) {
    return kEscapes1[window(held, n)];
}

/* gnubg menOffAll: the borne-off count, 0..15, as a thermometer of 3. */
static void men_off_all(const unsigned anBoard[25], float afInput[3]) {
    int menOff = 15;
    for (int i = 0; i < 25; i++)
        menOff -= (int)anBoard[i];
    if (menOff <= 5) {
        afInput[0] = menOff ? (float)menOff / 5.0f : 0.0f;
        afInput[1] = 0.0f;
        afInput[2] = 0.0f;
    } else if (menOff <= 10) {
        afInput[0] = 1.0f;
        afInput[1] = (float)(menOff - 5) / 5.0f;
        afInput[2] = 0.0f;
    } else {
        afInput[0] = 1.0f;
        afInput[1] = 1.0f;
        afInput[2] = (float)(menOff - 10) / 5.0f;
    }
}

typedef struct {
    int fAll;
    int anIntermediate[3];
    int nFaces;
    int nPips;
} Inter;

/* clang-format off */
/* Speedy's port of CalculateHalfInputs, unchanged but for C casts and the
 * escapes() of held_points above. Writes
 * afInput[I_BREAK_CONTACT .. I_BACKRESCAPES]. */
static void calculate_half_inputs(const unsigned anBoard[25],
                                  const unsigned anBoardOpp[25],
                                  float afInput[TPD_MORE]) {
  int i, j, k, l, nOppBack, n, aHit[39], nBoard;
  const unsigned held = held_points(anBoard), heldOpp = held_points(anBoardOpp);

  static const int aanCombination[24][5] = {
      {0, -1, -1, -1, -1},  {1, 2, -1, -1, -1},   {3, 4, 5, -1, -1},
      {6, 7, 8, 9, -1},     {10, 11, 12, -1, -1}, {13, 14, 15, 16, 17},
      {18, 19, 20, -1, -1}, {21, 22, 23, 24, -1}, {25, 26, 27, -1, -1},
      {28, 29, -1, -1, -1}, {30, -1, -1, -1, -1}, {31, 32, 33, -1, -1},
      {-1, -1, -1, -1, -1}, {-1, -1, -1, -1, -1}, {34, -1, -1, -1, -1},
      {35, -1, -1, -1, -1}, {-1, -1, -1, -1, -1}, {36, -1, -1, -1, -1},
      {-1, -1, -1, -1, -1}, {37, -1, -1, -1, -1}, {-1, -1, -1, -1, -1},
      {-1, -1, -1, -1, -1}, {-1, -1, -1, -1, -1}, {38, -1, -1, -1, -1}};

  const Inter *pi;
  static const Inter aIntermediate[39] = {
      {1, {0, 0, 0}, 1, 1},   {1, {0, 0, 0}, 1, 2},    {1, {1, 0, 0}, 2, 2},
      {1, {0, 0, 0}, 1, 3},   {0, {1, 2, 0}, 2, 3},    {1, {1, 2, 0}, 3, 3},
      {1, {0, 0, 0}, 1, 4},   {0, {1, 3, 0}, 2, 4},    {1, {2, 0, 0}, 2, 4},
      {1, {1, 2, 3}, 4, 4},   {1, {0, 0, 0}, 1, 5},    {0, {1, 4, 0}, 2, 5},
      {0, {2, 3, 0}, 2, 5},   {1, {0, 0, 0}, 1, 6},    {0, {1, 5, 0}, 2, 6},
      {0, {2, 4, 0}, 2, 6},   {1, {3, 0, 0}, 2, 6},    {1, {2, 4, 0}, 3, 6},
      {0, {1, 6, 0}, 2, 7},   {0, {2, 5, 0}, 2, 7},    {0, {3, 4, 0}, 2, 7},
      {0, {2, 6, 0}, 2, 8},   {0, {3, 5, 0}, 2, 8},    {1, {4, 0, 0}, 2, 8},
      {1, {2, 4, 6}, 4, 8},   {0, {3, 6, 0}, 2, 9},    {0, {4, 5, 0}, 2, 9},
      {1, {3, 6, 0}, 3, 9},   {0, {4, 6, 0}, 2, 10},   {1, {5, 0, 0}, 2, 10},
      {0, {5, 6, 0}, 2, 11},  {1, {6, 0, 0}, 2, 12},   {1, {4, 8, 0}, 3, 12},
      {1, {3, 6, 9}, 4, 12},  {1, {5, 10, 0}, 3, 15},  {1, {4, 8, 12}, 4, 16},
      {1, {6, 12, 0}, 3, 18}, {1, {5, 10, 15}, 4, 20}, {1, {6, 12, 18}, 4, 24}};

  static const int aaRoll[21][4] = {
      {0, 2, 5, 9},     {1, 8, 17, 24},   {3, 16, 27, 33}, {6, 23, 32, 35},
      {10, 29, 34, 37}, {13, 31, 36, 38}, {0, 1, 4, -1},   {0, 3, 7, -1},
      {1, 3, 12, -1},   {0, 6, 11, -1},   {1, 6, 15, -1},  {3, 6, 20, -1},
      {0, 10, 14, -1},  {1, 10, 19, -1},  {3, 10, 22, -1}, {6, 10, 26, -1},
      {0, 13, 18, -1},  {1, 13, 21, -1},  {3, 13, 25, -1}, {6, 13, 28, -1},
      {10, 13, 30, -1}};

  struct {
    int nChequers;
    int nPips;
  } aRoll[21];

  {
    int np = 0;
    for (nOppBack = 24; nOppBack >= 0; --nOppBack)
      if (anBoardOpp[nOppBack])
        break;
    nOppBack = 23 - nOppBack;
    for (i = nOppBack + 1; i < 25; i++)
      if (anBoard[i])
        np += (i + 1 - nOppBack) * anBoard[i];
    afInput[I_BREAK_CONTACT] = (float)(np) / (15 + 152.0f);
  }
  {
    unsigned int p = 0;
    for (i = 0; i < nOppBack; i++)
      if (anBoard[i])
        p += (i + 1) * anBoard[i];
    afInput[I_FREEPIP] = (float)(p) / 100.0f;
  }
  {
    int t = 0;
    int no = 0;
    int m = (nOppBack >= 11) ? nOppBack : 11;
    t += 24 * anBoard[24];
    no += anBoard[24];
    for (i = 23; i > m; --i) {
      if (anBoard[i] && anBoard[i] != 2) {
        int ns = ((anBoard[i] > 2) ? (anBoard[i] - 2) : 1);
        no += ns;
        t += i * ns;
      }
    }
    for (; i >= 6; --i) {
      if (anBoard[i]) {
        int nc = anBoard[i];
        no += nc;
        t += i * nc;
      }
    }
    for (i = 5; i >= 0; --i) {
      if (anBoard[i] > 2) {
        t += i * (anBoard[i] - 2);
        no += (anBoard[i] - 2);
      } else if (anBoard[i] < 2) {
        int nm = (2 - anBoard[i]);
        if (no >= nm) {
          t -= i * nm;
          no -= nm;
        }
      }
    }
    afInput[I_TIMING] = (float)(t) / 100.0f;
  }
  {
    int nBack;
    for (nBack = 24; nBack >= 0; --nBack)
      if (anBoard[nBack])
        break;
    afInput[I_BACK_CHEQUER] = (float)(nBack) / 24.0f;
    for (i = ((nBack == 24) ? 23 : nBack); i >= 0; --i)
      if (anBoard[i] >= 2)
        break;
    afInput[I_BACK_ANCHOR] = (float)(i) / 24.0f;
    n = 0;
    for (j = 18; j <= i; ++j)
      if (anBoard[j] >= 2) {
        n = 24 - j;
        break;
      }
    if (n == 0)
      for (j = 17; j >= 12; --j)
        if (anBoard[j] >= 2) {
          n = 24 - j;
          break;
        }
    afInput[I_FORWARD_ANCHOR] = n == 0 ? 2.0f : (float)(n) / 6.0f;
  }

  nBoard = 0;
  for (i = 0; i < 6; i++)
    if (anBoard[i] >= 2)
      nBoard++;

  memset(aHit, 0, sizeof(aHit));

  for (i = (nBoard > 2) ? 23 : 21; i >= 0; i--)
    if (anBoardOpp[i] == 1)
      for (j = 24 - i; j < 25; j++)
        if (anBoard[j] && !(j < 6 && anBoard[j] == 2))
          for (n = 0; n < 5; n++) {
            if (aanCombination[j - 24 + i][n] == -1)
              break;
            pi = aIntermediate + aanCombination[j - 24 + i][n];
            if (pi->fAll) {
              if (pi->nFaces > 1)
                for (k = 0; k < 3 && pi->anIntermediate[k] > 0; k++)
                  if (anBoardOpp[i - pi->anIntermediate[k]] > 1)
                    goto cannot_hit;
            } else {
              if (anBoardOpp[i - pi->anIntermediate[0]] > 1 &&
                  anBoardOpp[i - pi->anIntermediate[1]] > 1)
                goto cannot_hit;
            }
            aHit[aanCombination[j - 24 + i][n]] |= 1 << j;
          cannot_hit:;
          }

  memset(aRoll, 0, sizeof(aRoll));

  if (!anBoard[24]) {
    for (i = 0; i < 21; i++) {
      n = -1;
      for (j = 0; j < 4; j++) {
        int r = aaRoll[i][j];
        if (r < 0)
          break;
        if (!aHit[r])
          continue;
        pi = aIntermediate + r;
        if (pi->nFaces == 1) {
          k = msb32((unsigned)(aHit[r]));
          if (n != k || anBoard[k] > 1)
            aRoll[i].nChequers++;
          n = k;
          if (k - pi->nPips + 1 > aRoll[i].nPips)
            aRoll[i].nPips = k - pi->nPips + 1;
          if (aaRoll[i][3] >= 0 && (aHit[r] & ~(1 << k)))
            aRoll[i].nChequers++;
        } else {
          if (!aRoll[i].nChequers)
            aRoll[i].nChequers = 1;
          k = msb32((unsigned)(aHit[r]));
          if (k - pi->nPips + 1 > aRoll[i].nPips)
            aRoll[i].nPips = k - pi->nPips + 1;
          for (l = 0; l < 3 && pi->anIntermediate[l] > 0; l++)
            if (anBoardOpp[23 - k + pi->anIntermediate[l]] == 1) {
              aRoll[i].nChequers++;
              break;
            }
        }
      }
    }
  } else if (anBoard[24] == 1) {
    for (i = 0; i < 21; i++) {
      n = 0;
      for (j = 0; j < 4; j++) {
        int r = aaRoll[i][j];
        if (r < 0)
          break;
        if (!aHit[r])
          continue;
        pi = aIntermediate + r;
        if (pi->nFaces == 1) {
          for (k = msb32((unsigned)(aHit[r])); k > 0; k--) {
            if (aHit[r] & (1 << k)) {
              if (n && k != 24)
                break;
              if (k != 24) {
                int npip = aIntermediate[aaRoll[i][1 - j]].nPips;
                if (anBoardOpp[npip - 1] > 1)
                  break;
                n = 1;
              }
              aRoll[i].nChequers++;
              if (k - pi->nPips + 1 > aRoll[i].nPips)
                aRoll[i].nPips = k - pi->nPips + 1;
            }
          }
        } else {
          if (!(aHit[r] & (1 << 24)))
            continue;
          if (!aRoll[i].nChequers)
            aRoll[i].nChequers = 1;
          if (25 - pi->nPips > aRoll[i].nPips)
            aRoll[i].nPips = 25 - pi->nPips;
          for (k = 0; k < 3 && pi->anIntermediate[k] > 0; k++)
            if (anBoardOpp[pi->anIntermediate[k] + 1] == 1) {
              aRoll[i].nChequers++;
              break;
            }
        }
      }
    }
  } else {
    for (i = 0; i < 21; i++) {
      for (j = 0; j < 2; j++) {
        int r = aaRoll[i][j];
        if (!(aHit[r] & (1 << 24)))
          continue;
        pi = aIntermediate + r;
        if (pi->nFaces != 1)
          continue;
        aRoll[i].nChequers++;
        if (25 - pi->nPips > aRoll[i].nPips)
          aRoll[i].nPips = 25 - pi->nPips;
      }
    }
  }

  {
    int np = 0;
    int n1 = 0;
    int n2 = 0;
    for (i = 0; i < 6; i++) {
      int nc = aRoll[i].nChequers;
      np += aRoll[i].nPips;
      if (nc > 0) {
        n1 += 1;
        if (nc > 1)
          n2 += 1;
      }
    }
    for (; i < 21; i++) {
      int nc = aRoll[i].nChequers;
      np += aRoll[i].nPips * 2;
      if (nc > 0) {
        n1 += 2;
        if (nc > 1)
          n2 += 2;
      }
    }
    afInput[I_PIPLOSS] = (float)(np) / (12.0f * 36.0f);
    afInput[I_P1] = (float)(n1) / 36.0f;
    afInput[I_P2] = (float)(n2) / 36.0f;
  }

  afInput[I_BACKESCAPES] =
      (float)(escapes(held, 23 - nOppBack)) / 36.0f;
  afInput[I_BACKRESCAPES] =
      (float)(escapes1(held, 23 - nOppBack)) / 36.0f;

  for (n = 36, i = 15; i < 24 - nOppBack; i++)
    if ((j = escapes(held, i)) < n)
      n = j;
  afInput[I_ACONTAIN] = (float)(36 - n) / 36.0f;
  afInput[I_ACONTAIN2] = afInput[I_ACONTAIN] * afInput[I_ACONTAIN];

  if (nOppBack < 0) {
    i = 15;
    n = 36;
  }
  for (; i < 24; i++)
    if ((j = escapes(held, i)) < n)
      n = j;
  afInput[I_CONTAIN] = (float)(36 - n) / 36.0f;
  afInput[I_CONTAIN2] = afInput[I_CONTAIN] * afInput[I_CONTAIN];

  for (n = 0, i = 6; i < 25; i++)
    if (anBoard[i])
      n += (i - 5) * anBoard[i] * escapes(heldOpp, i);
  afInput[I_MOBILITY] = (float)(n) / 3600.0f;

  j = 0;
  n = 0;
  for (i = 0; i < 25; i++) {
    int ni = anBoard[i];
    if (ni) {
      j += ni;
      n += i * ni;
    }
  }
  // gnubg's contact net never sees a side with no checkers on the board, so it
  // divides by j here unguarded (cppcheck-suppress zerodiv in eval.c). This
  // encoder is a general policy that could be handed such a board (e.g. a
  // fully-borne-off, terminal side), so guard the division: an empty side has
  // no spread, hence moment 0.
  if (j == 0) {
    afInput[I_MOMENT2] = 0.0f;
  } else {
    n = (n + j - 1) / j;
    j = 0;
    for (k = 0, i = n + 1; i < 25; i++) {
      int ni = anBoard[i];
      if (ni) {
        j += ni;
        k += ni * (i - n) * (i - n);
      }
    }
    if (j)
      k = (k + j - 1) / j;
    afInput[I_MOMENT2] = (float)(k) / 400.0f;
  }

  if (anBoard[24] > 0) {
    int loss = 0;
    int two = anBoard[24] > 1;
    for (i = 0; i < 6; ++i) {
      if (anBoardOpp[i] > 1) {
        loss += 4 * (i + 1);
        for (j = i + 1; j < 6; ++j) {
          if (anBoardOpp[j] > 1)
            loss += 2 * (i + j + 2);
          else if (two)
            loss += 2 * (i + 1);
        }
      } else if (two) {
        for (j = i + 1; j < 6; ++j)
          if (anBoardOpp[j] > 1)
            loss += 2 * (j + 1);
      }
    }
    afInput[I_ENTER] = (float)(loss) / (36.0f * (49.0f / 6.0f));
  } else {
    afInput[I_ENTER] = 0.0f;
  }

  n = 0;
  for (i = 0; i < 6; i++)
    n += anBoardOpp[i] > 1;
  afInput[I_ENTER2] = (float)(36 - (n - 6) * (n - 6)) / 36.0f;

  {
    int pa = -1;
    int w = 0;
    int tot = 0;
    for (int np = 23; np > 0; --np) {
      if (anBoard[np] >= 2) {
        if (pa == -1) {
          pa = np;
          continue;
        }
        int d = pa - np;
        static const int ac[23] = {11, 11, 11, 11, 11, 11, 11, 6, 5, 4, 3, 2,
                                   0,  0,  0,  0,  0,  0,  0,  0, 0, 0, 0};
        w += ac[d] * anBoard[pa];
        tot += anBoard[pa];
      }
    }
    afInput[I_BACKBONE] =
        tot ? 1.0f - ((float)(w) / ((float)(tot) * 11.0f))
            : 0.0f;
  }

  {
    unsigned int nAc = 0;
    for (i = 18; i < 24; ++i)
      if (anBoard[i] > 1)
        ++nAc;
    afInput[I_BACKG] = 0.0f;
    afInput[I_BACKG1] = 0.0f;
    if (nAc >= 1) {
      unsigned int tot = 0;
      for (i = 18; i < 25; ++i)
        tot += anBoard[i];
      if (nAc > 1)
        afInput[I_BACKG] = (float)(tot - 3) / 4.0f;
      else
        afInput[I_BACKG1] = (float)(tot) / 8.0f;
    }
  }
}

/* clang-format on */

void tpd_side(const unsigned own[25], const unsigned opp[25],
              float out[TPD_MORE]) {
    men_off_all(own, out + I_OFF1);
    calculate_half_inputs(own, opp, out);
}

/* Each side's checkers from its own ace, as gnubg counts them. */
static void sides(const GameState *s, unsigned own[25], unsigned opp[25]) {
    for (int p = 1; p <= 24; p++) {
        int mine = s->checkers[p], theirs = -s->checkers[BAR - p];
        own[p - 1] = mine > 0 ? (unsigned)mine : 0;
        opp[p - 1] = theirs > 0 ? (unsigned)theirs : 0;
    }
    own[24] = (unsigned)s->checkers[BAR];
    opp[24] = (unsigned)-s->checkers[OPP_BAR];
}

#define EMIT(i, v)                                                          \
    do {                                                                    \
        float v_ = (v);                                                     \
        if (v_ != 0.0f) {                                                   \
            idx[n] = (uint16_t)(i);                                         \
            val[n++] = v_;                                                  \
        }                                                                   \
    } while (0)

/* The 194 features the two encodings share: the points, then the bars.
 * Returns how many are not zero. */
static int encode_board(const GameState *s, uint16_t *idx, float *val) {
    int n = 0;
    for (int p = 1; p <= 24; p++) {
        int c = s->checkers[p], base = (p - 1) * 8;
        if (c > 0)
            EMIT(c <= 3 ? base + c - 1 : base + 3, c <= 3 ? 1.0f : (float)(c - 3));
        else if (c < 0)
            EMIT(c >= -3 ? base + 3 - c : base + 7, c >= -3 ? -1.0f : (float)(c + 3));
    }
    EMIT(TPD_BAR, (float)s->checkers[BAR] * 0.5f);
    EMIT(TPD_BAR + 1, (float)s->checkers[OPP_BAR] * 0.5f);
    return n;
}

int tesauro_encode(const GameState *s, uint16_t idx[TESAURO_ACTIVE_MAX],
                   float val[TESAURO_ACTIVE_MAX]) {
    int n = encode_board(s, idx, val);
    GameState opp = state_next(s);
    EMIT(TESAURO_OFF, (float)(CHECKERS - state_checkers(s)) / 15.0f);
    EMIT(TESAURO_OFF + 1, -(float)(CHECKERS - state_checkers(&opp)) / 15.0f);
    return n;
}

void tesauro_encode_dense(const GameState *s, float out[TESAURO_FEATURES]) {
    uint16_t idx[TESAURO_ACTIVE_MAX];
    float val[TESAURO_ACTIVE_MAX];
    memset(out, 0, TESAURO_FEATURES * sizeof *out);
    for (int i = 0, n = tesauro_encode(s, idx, val); i < n; i++)
        out[idx[i]] = val[i];
}

int tpd_encode(const GameState *s, uint16_t idx[TPD_ACTIVE_MAX],
               float val[TPD_ACTIVE_MAX]) {
    int n = encode_board(s, idx, val);
    unsigned own[25], opp[25];
    float more[TPD_MORE];
    sides(s, own, opp);
    tpd_side(own, opp, more);
    for (int i = 0; i < TPD_MORE; i++)
        EMIT(TPD_MORE_ON_TURN + i, more[i]);
    tpd_side(opp, own, more);
    for (int i = 0; i < TPD_MORE; i++)
        EMIT(TPD_MORE_OPP + i, more[i]);
    return n;
}
#undef EMIT

void tpd_encode_dense(const GameState *s, float out[TPD_FEATURES]) {
    uint16_t idx[TPD_ACTIVE_MAX];
    float val[TPD_ACTIVE_MAX];
    memset(out, 0, TPD_FEATURES * sizeof *out);
    for (int i = 0, n = tpd_encode(s, idx, val); i < n; i++)
        out[idx[i]] = val[i];
}
