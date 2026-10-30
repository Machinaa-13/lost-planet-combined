// Recovers MT property registrations by emulating each class's createProperty (vtable slot 3).
//
// createProperty(MtPropertyList* list) fills a 0x28-byte MtProperty descriptor on the stack and calls
// MtPropertyList::add (0x0045AA80, thiscall, 1 arg) once per field:
//   +00 name  +04 u16 type  +06 u16 attr  +08 owner  +0C field address | getter  +10 count | arg
//   +14 setter / extra  +18 +1C extra  +20 +24 list links (filled by add)
// We run the function in Ghidra's p-code emulator with a fake `this` whose first dword is the class
// vtable, trap every call to add (record the descriptor, then return without running it), and trace the
// custom-type ctors (0x00791580 / 0x007914D0) to capture their type-name argument.
// Parent createProperty calls run normally, so each run lists inherited fields too.
//
// Read-only. Args: <dti_vfuncs.csv> <props_raw.csv> <props_funcs.csv>
// @category LPC
import ghidra.app.emulator.EmulatorHelper;
import ghidra.app.script.GhidraScript;
import ghidra.pcode.memstate.MemoryFaultHandler;
import ghidra.program.model.address.*;
import ghidra.program.model.mem.*;
import java.io.*;
import java.math.BigInteger;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.util.*;

public class EmuProps extends GhidraScript {
    static final long THIS = 0x20000000L, LIST = 0x21000000L, STACK = 0x2FFF0000L, RET_MAGIC = 0x00001000L;
    static final long ADD = 0x0045AA80L, CUSTOM_A = 0x00791580L, CUSTOM_B = 0x007914D0L;
    // MtProperty pool allocator (cdecl, no args). Some createProperty bodies inline "add" and call it directly.
    static final long PROP_ALLOC = 0x0078F6C0L, POOL = 0x22000000L;
    static final int MAX_STEPS = 400000;

    EmulatorHelper emu;
    MemoryBlock text;

    @Override
    public void run() throws Exception {
        String[] a = getScriptArgs();
        text = currentProgram.getMemory().getBlock(".text");
        // distinct slot-3 targets, first (introducing) class wins
        LinkedHashMap<Long, String[]> targets = new LinkedHashMap<>();
        List<String> lines = Files.readAllLines(Paths.get(a[0]));
        for (int i = 1; i < lines.size(); i++) {
            String[] c = lines.get(i).split(",");
            if (!c[2].equals("3")) continue;
            long t = Long.decode(c[3]);
            if (t == 0x0053ACD0L) continue;  // empty stub: ret 4
            targets.putIfAbsent(t, new String[] { c[0], c[1] });
        }
        println("targets " + targets.size());
        int done = 0, ok = 0;
        try (PrintWriter pw = new PrintWriter(new OutputStreamWriter(new FileOutputStream(a[1]), StandardCharsets.UTF_8));
             PrintWriter fw = new PrintWriter(new OutputStreamWriter(new FileOutputStream(a[2]), StandardCharsets.UTF_8))) {
            pw.println("target,class,seq,name,type,attr,owner_off,addr_off,count,p0c,p10,p14,p18,p1c,custom_type");
            fw.println("target,class,status,steps,props,detail");
            for (Map.Entry<Long, String[]> e : targets.entrySet()) {
                if (monitor.isCancelled()) break;
                if (emu == null || done % 50 == 0) newEmu();
                String[] r = emulate(e.getKey(), e.getValue()[0], Long.decode(e.getValue()[1]), pw);
                fw.println(String.format("0x%08x,%s,%s", e.getKey(), e.getValue()[0], String.join(",", r)));
                if (r[0].equals("ok")) ok++;
                if (++done % 100 == 0) { println("LPC_PROGRESS " + done + " ok=" + ok); pw.flush(); fw.flush(); }
            }
        } finally {
            if (emu != null) emu.dispose();
        }
        println("LPC_DONE targets=" + done + " ok=" + ok);
    }

    void newEmu() {
        if (emu != null) emu.dispose();
        emu = new EmulatorHelper(currentProgram);
        emu.setMemoryFaultHandler(new MemoryFaultHandler() {
            public boolean uninitializedRead(Address ad, int size, byte[] buf, int off) {
                Arrays.fill(buf, off, off + size, (byte) 0);
                return true;
            }
            public boolean unknownAddress(Address ad, boolean write) { return false; }
        });
    }

    Address ad(long v) { return toAddr(v); }

    long rd32(long addr) {
        byte[] b = emu.readMemory(ad(addr), 4);
        return (b[0] & 0xffL) | (b[1] & 0xffL) << 8 | (b[2] & 0xffL) << 16 | (b[3] & 0xffL) << 24;
    }

    int rd16(long addr) {
        byte[] b = emu.readMemory(ad(addr), 2);
        return (b[0] & 0xff) | (b[1] & 0xff) << 8;
    }

    String str(long p) {
        if (p == 0) return "";
        try {
            // MT field names are ASCII or Shift-JIS (Japanese labels)
            byte[] b = emu.readMemory(ad(p), 160);
            int n = 0;
            while (n < b.length && b[n] != 0) n++;
            String s = new String(b, 0, n, java.nio.charset.Charset.forName("MS932"));
            return s.replace(",", ";").replace("\"", "'").replace("\n", " ").replace("\r", " ");
        } catch (Exception x) { return "?"; }
    }

    String[] emulate(long target, String cls, long vtable, PrintWriter pw) {
        // fresh object: clear the area we use for `this`
        emu.writeMemory(ad(THIS), new byte[0x8000]);
        emu.writeMemoryValue(ad(THIS), 4, vtable);
        emu.writeMemory(ad(LIST), new byte[0x40]);
        long esp = STACK;
        esp -= 4; emu.writeMemoryValue(ad(esp), 4, LIST);
        esp -= 4; emu.writeMemoryValue(ad(esp), 4, RET_MAGIC);
        for (String reg : new String[] { "EAX", "EBX", "EDX", "ESI", "EDI", "EBP" }) emu.writeRegister(reg, 0);
        emu.writeRegister("ESP", esp);
        emu.writeRegister("ECX", THIS);
        emu.writeRegister("EIP", target);
        Map<Long, String> customType = new HashMap<>();
        int seq = 0, steps = 0, recovered = 0;
        String lastFail = "";
        List<Long> pooled = new ArrayList<>();
        try {
            while (steps < MAX_STEPS) {
                long pc = emu.getExecutionAddress().getOffset();
                if (pc == RET_MAGIC) {
                    // nodes handed out by the pool hook were filled in by inlined adds
                    for (long n : pooled) record(pw, target, cls, seq++, n, customType.get(n));
                    return new String[] { recovered == 0 ? "ok" : "ok_recovered", "" + steps, "" + seq,
                        (recovered == 0 ? "" : recovered + " faked calls; last " + lastFail) + (pooled.isEmpty() ? "" : " pooled=" + pooled.size()) };
                }
                if (pc == PROP_ALLOC) {
                    long sp = emu.readRegister("ESP").longValue();
                    long n = POOL + 0x40L * pooled.size();
                    emu.writeMemory(ad(n), new byte[0x40]);
                    pooled.add(n);
                    emu.writeRegister("EAX", n);
                    emu.writeRegister("ESP", sp + 4);
                    emu.writeRegister("EIP", rd32(sp));
                    continue;
                }
                boolean bad = pc < text.getStart().getOffset() || pc > text.getEnd().getOffset()
                    || currentProgram.getListing().getInstructionAt(ad(pc)) == null;
                if (bad && recovered < 64 && fakeReturn()) {
                    recovered++;
                    lastFail = String.format("pc=0x%08x", pc);
                    continue;
                }
                if (pc == ADD) {
                    long sp = emu.readRegister("ESP").longValue();
                    long ret = rd32(sp), d = rd32(sp + 4);
                    record(pw, target, cls, seq++, d, customType.remove(d));
                    emu.writeRegister("EAX", d);
                    emu.writeRegister("ESP", sp + 8);
                    emu.writeRegister("EIP", ret);
                    continue;
                }
                if (pc == CUSTOM_A || pc == CUSTOM_B) {
                    long sp = emu.readRegister("ESP").longValue();
                    long self = emu.readRegister("ECX").longValue();
                    customType.put(self, str(rd32(sp + 12)));
                }
                if (pc < text.getStart().getOffset() || pc > text.getEnd().getOffset())
                    return new String[] { "left_text", "" + steps, "" + seq, String.format("pc=0x%08x", pc) };
                if (!emu.step(monitor))
                    return new String[] { "emu_error", "" + steps, "" + seq, String.valueOf(emu.getLastError()).replace(",", ";").replace("\n", " ") };
                steps++;
            }
            return new String[] { "step_limit", "" + steps, "" + seq, "" };
        } catch (Exception x) {
            return new String[] { "exception", "" + steps, "" + seq, x.toString().replace(",", ";").replace("\n", " ") };
        }
    }

    // We are at a bad PC. If we got here through a CALL ([ESP] = an address right after a CALL in .text),
    // pretend the callee returned 0: pop the return address and resume after the call.
    boolean fakeReturn() {
        long sp = emu.readRegister("ESP").longValue();
        long ret = rd32(sp);
        if (ret == RET_MAGIC) {  // tail jump from createProperty itself through a null pointer
            emu.writeRegister("EIP", RET_MAGIC);
            return true;
        }
        if (ret < text.getStart().getOffset() || ret > text.getEnd().getOffset()) return false;
        ghidra.program.model.listing.Instruction prev = currentProgram.getListing().getInstructionBefore(ad(ret));
        if (prev == null || !prev.getFlowType().isCall() || prev.getMaxAddress().getOffset() + 1 != ret) return false;
        emu.writeRegister("EAX", 0);
        emu.writeRegister("ESP", sp + 4);
        emu.writeRegister("EIP", ret);
        return true;
    }

    void record(PrintWriter pw, long target, String cls, int seq, long d, String ctype) {
        String name = str(rd32(d));
        int type = rd16(d + 4), attr = rd16(d + 6);
        long owner = rd32(d + 8), fa = rd32(d + 0xC);
        long cnt = rd32(d + 0x10), p14 = rd32(d + 0x14), p18 = rd32(d + 0x18), p1c = rd32(d + 0x1C);
        String ownerOff = owner >= THIS && owner < THIS + 0x1000000 ? Long.toString(owner - THIS) : "";
        String addrOff = fa >= THIS && fa < THIS + 0x1000000 ? Long.toString(fa - THIS) : "";
        pw.println(String.format("0x%08x,%s,%d,%s,%d,0x%x,%s,%s,%d,0x%x,0x%x,0x%x,0x%x,0x%x,%s",
            target, cls, seq, name, type, attr, ownerOff, addrOff, cnt, fa, cnt, p14, p18, p1c, ctype == null ? "" : ctype));
    }
}
