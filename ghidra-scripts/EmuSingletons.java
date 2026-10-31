// Finds where MT systems store their instance pointer: emulates each class's MyDTI::newInstance with a
// fake MT allocator (global [0x0184FBD8] -> fake allocator whose vtable+0x14 alloc(size, align) returns a
// fake `this`), tracks memory writes, and reports every .data/.bss dword that ends up holding `this`.
// Read-only. Args: <dti.csv> <out.csv> [class-prefix regex, default ^s]
// @category LPC
import ghidra.app.emulator.EmulatorHelper;
import ghidra.app.script.GhidraScript;
import ghidra.pcode.memstate.MemoryFaultHandler;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.mem.*;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.util.*;

public class EmuSingletons extends GhidraScript {
    static final long THIS = 0x20000000L, STACK = 0x2FFF0000L, RET_MAGIC = 0x00001000L;
    static final long ALLOC_GLOBAL = 0x0184FBD8L, FAKE_ALLOC = 0x23000000L, FAKE_VT = 0x23001000L, ALLOC_HOOK = 0x00002000L;
    static final int MAX_STEPS = 3000000;
    EmulatorHelper emu;
    MemoryBlock text, data;

    @Override
    public void run() throws Exception {
        String[] a = getScriptArgs();
        String re = a.length > 2 ? a[2] : "^s";
        text = currentProgram.getMemory().getBlock(".text");
        data = currentProgram.getMemory().getBlock(".data");
        List<String> lines = Files.readAllLines(Paths.get(a[0]));
        String[] hdr = lines.get(0).split(",");
        int iName = idx(hdr, "name"), iNi = idx(hdr, "new_instance"), iVt = idx(hdr, "dti_vtable");
        int n = 0;
        try (PrintWriter w = new PrintWriter(new OutputStreamWriter(new FileOutputStream(a[1]), StandardCharsets.UTF_8))) {
            w.println("class,new_instance,status,steps,globals");
            for (int i = 1; i < lines.size(); i++) {
                String[] c = lines.get(i).split(",", -1);
                if (!c[iName].matches(re + ".*") || c[iNi].isEmpty() || c[iVt].equals("0x016df930")) continue;
                long ni = Long.decode(c[iNi]);
                String[] r = emulate(ni);
                w.println(c[iName] + "," + c[iNi] + "," + String.join(",", r));
                if (++n % 25 == 0) { println("LPC_PROGRESS " + n); w.flush(); }
            }
        } finally {
            if (emu != null) emu.dispose();
        }
        println("LPC_DONE classes=" + n);
    }

    static int idx(String[] h, String k) { for (int i = 0; i < h.length; i++) if (h[i].equals(k)) return i; return -1; }

    long rd32(long addr) {
        byte[] b = emu.readMemory(toAddr(addr), 4);
        return (b[0] & 0xffL) | (b[1] & 0xffL) << 8 | (b[2] & 0xffL) << 16 | (b[3] & 0xffL) << 24;
    }

    String[] emulate(long ni) throws Exception {
        if (emu != null) emu.dispose();
        emu = new EmulatorHelper(currentProgram);
        emu.setMemoryFaultHandler(new MemoryFaultHandler() {
            public boolean uninitializedRead(Address ad, int size, byte[] buf, int off) { Arrays.fill(buf, off, off + size, (byte) 0); return true; }
            public boolean unknownAddress(Address ad, boolean write) { return false; }
        });
        emu.writeMemoryValue(toAddr(ALLOC_GLOBAL), 4, FAKE_ALLOC);
        emu.writeMemoryValue(toAddr(FAKE_ALLOC), 4, FAKE_VT);
        for (int k = 0; k < 16; k++) emu.writeMemoryValue(toAddr(FAKE_VT + 4L * k), 4, k == 5 ? ALLOC_HOOK : RET_MAGIC + 0x10);
        emu.enableMemoryWriteTracking(true);
        long esp = STACK - 4;
        emu.writeMemoryValue(toAddr(esp), 4, RET_MAGIC);
        emu.writeRegister("ESP", esp);
        emu.writeRegister("ECX", 0);
        emu.writeRegister("EIP", ni);
        int steps = 0, faked = 0;
        String status = "step_limit";
        while (steps < MAX_STEPS) {
            long pc = emu.getExecutionAddress().getOffset();
            if (pc == RET_MAGIC) { status = faked == 0 ? "ok" : "ok_recovered"; break; }
            if (pc == ALLOC_HOOK) {  // thiscall alloc(size, align): return the fake object, pop 2 args
                long sp = emu.readRegister("ESP").longValue();
                emu.writeRegister("EAX", THIS);
                emu.writeRegister("ESP", sp + 12);
                emu.writeRegister("EIP", rd32(sp));
                continue;
            }
            boolean bad = pc < text.getStart().getOffset() || pc > text.getEnd().getOffset()
                || currentProgram.getListing().getInstructionAt(toAddr(pc)) == null;
            if (bad) {
                if (faked < 64 && fakeReturn()) { faked++; continue; }
                status = String.format("left_text pc=0x%08x", pc);
                break;
            }
            if (!emu.step(monitor)) { status = "emu_error " + String.valueOf(emu.getLastError()).replace(",", ";"); break; }
            steps++;
        }
        // .data/.bss dwords holding `this`
        StringBuilder g = new StringBuilder();
        AddressSetView ws = emu.getTrackedMemoryWriteSet();
        Set<Long> seen = new TreeSet<>();
        for (AddressRange r : ws) {
            long lo = Math.max(r.getMinAddress().getOffset(), data.getStart().getOffset()) & ~3L;
            long hi = Math.min(r.getMaxAddress().getOffset(), data.getEnd().getOffset());
            for (long x = lo; x <= hi; x += 4) if (rd32(x) == THIS) seen.add(x);
        }
        for (long x : seen) { if (g.length() > 0) g.append(' '); g.append(String.format("0x%08x", x)); }
        return new String[] { status.replace(",", ";"), "" + steps, g.toString() };
    }

    boolean fakeReturn() {
        long sp = emu.readRegister("ESP").longValue();
        long ret = rd32(sp);
        if (ret == RET_MAGIC) { emu.writeRegister("EIP", RET_MAGIC); return true; }
        if (ret < text.getStart().getOffset() || ret > text.getEnd().getOffset()) return false;
        Instruction prev = currentProgram.getListing().getInstructionBefore(toAddr(ret));
        if (prev == null || !prev.getFlowType().isCall() || prev.getMaxAddress().getOffset() + 1 != ret) return false;
        emu.writeRegister("EAX", 0);
        emu.writeRegister("ESP", sp + 4);
        emu.writeRegister("EIP", ret);
        return true;
    }
}
