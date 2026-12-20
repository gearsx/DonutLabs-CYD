#pragma once
// DL_STR("Donut Labs text", "original text"): the on-screen wording for this
// build. Donut Labs carries no SquachWatch name and no mascot on screen;
// every other build keeps its original words unchanged.
#if defined(DONUT_LABS)
#define DL_STR(donut, stock) donut
#else
#define DL_STR(donut, stock) stock
#endif
