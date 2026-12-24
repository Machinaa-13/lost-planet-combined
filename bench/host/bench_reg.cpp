// The part of ours.dll that hands the registered functions to bench_host.exe. (bench_reg.h is force-included)
namespace bench {
extern "C" { __declspec(dllexport) int bench_count; __declspec(dllexport) Entry bench_entries[4096]; }
int Add(const Entry& e) { if (bench_count < 4096) bench_entries[bench_count++] = e; return bench_count; }
}
