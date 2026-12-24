// Linked last of our own sources: everything after this function is library code, which CHECK does not count as ours.
extern "C" __declspec(dllexport) __declspec(noinline) int bench_code_end(int x) { volatile int y = x; return y + 1; }
