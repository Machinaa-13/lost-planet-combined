// Exploration helper. Reads commands from a file, writes results to another.
// Output may contain decompiled code: write it only under work/scratch (gitignored).
// Commands (one per line):
//   syms <regex>              symbols whose full name matches
//   findstr <text>            exact C strings in memory, with references to them
//   refs <addr>               references to address
//   dis <addr> <n>            n instructions from addr
//   decomp <addr>             decompile function containing addr
//   dword <addr> <n>          n dwords from addr
//   func <addr>               function info at addr
// Args: <cmds.txt> <out.txt>
// @category LPC
import ghidra.app.decompiler.*;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.mem.*;
import ghidra.program.model.symbol.*;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.util.*;
import java.util.regex.*;

public class Probe extends GhidraScript {
    PrintWriter w;
    DecompInterface di;

    @Override
    public void run() throws Exception {
        String[] a = getScriptArgs();
        List<String> cmds = Files.readAllLines(Paths.get(a[0]));
        w = new PrintWriter(new OutputStreamWriter(new FileOutputStream(a[1]), StandardCharsets.UTF_8));
        try {
            for (String line : cmds) {
                line = line.trim();
                if (line.isEmpty() || line.startsWith("#")) continue;
                w.println("### " + line);
                String[] p = line.split("\\s+", 2);
                try {
                    switch (p[0]) {
                        case "syms": syms(p[1]); break;
                        case "findstr": findstr(p[1]); break;
                        case "refs": refs(addr(p[1])); break;
                        case "dis": { String[] q = p[1].split("\\s+"); dis(addr(q[0]), Integer.parseInt(q[1])); break; }
                        case "decomp": decomp(addr(p[1])); break;
                        case "dword": { String[] q = p[1].split("\\s+"); dword(addr(q[0]), Integer.parseInt(q[1])); break; }
                        case "func": func(addr(p[1])); break;
                        case "disp": { String[] q = p[1].split("\\s+"); disp(q[0], Long.parseLong(q[1].replace("0x", ""), 16)); break; }
                        default: w.println("?? unknown");
                    }
                } catch (Exception e) { w.println("ERR " + e); }
                w.flush();
            }
        } finally {
            w.close();
            if (di != null) di.dispose();
        }
        println("LPC_DONE");
    }

    Address addr(String s) { return toAddr(Long.parseLong(s.replace("0x", ""), 16)); }

    String fn(Address a) {
        Function f = getFunctionContaining(a);
        return f == null ? "-" : f.getName(true) + "@" + f.getEntryPoint();
    }

    void syms(String re) {
        Pattern pat = Pattern.compile(re);
        int n = 0;
        for (Symbol s : currentProgram.getSymbolTable().getAllSymbols(true)) {
            String nm = s.getName(true);
            if (pat.matcher(nm).find()) {
                w.println(s.getAddress() + " " + s.getSymbolType() + " " + nm);
                if (++n >= 300) { w.println("...truncated"); break; }
            }
        }
        w.println("count>=" + n);
    }

    void findstr(String text) throws Exception {
        byte[] pat = (text + "\0").getBytes(StandardCharsets.US_ASCII);
        Memory mem = currentProgram.getMemory();
        for (MemoryBlock b : mem.getBlocks()) {
            if (b.isExecute() || !b.isInitialized()) continue;
            Address s = b.getStart();
            while (true) {
                Address f = mem.findBytes(s, b.getEnd(), pat, null, true, monitor);
                if (f == null) break;
                // must be start of string
                byte prev = mem.getByte(f.subtract(1));
                if (prev == 0) {
                    w.println("str @" + f);
                    refs(f);
                }
                s = f.add(1);
            }
        }
    }

    void refs(Address a) {
        int n = 0;
        for (Reference r : getReferencesTo(a)) {
            Instruction ins = getInstructionAt(r.getFromAddress());
            w.println("  ref from " + r.getFromAddress() + " " + r.getReferenceType() + " in " + fn(r.getFromAddress()) + (ins != null ? "  | " + ins : "  | data"));
            if (++n >= 60) { w.println("  ...truncated"); break; }
        }
        if (n == 0) w.println("  (no refs)");
    }

    void dis(Address a, int n) {
        Instruction ins = getInstructionAt(a);
        if (ins == null) ins = getInstructionAfter(a);
        for (int i = 0; i < n && ins != null; i++) {
            w.println("  " + ins.getAddress() + "  " + ins);
            ins = ins.getNext();
        }
    }

    void dword(Address a, int n) throws Exception {
        Memory mem = currentProgram.getMemory();
        for (int i = 0; i < n; i++) {
            Address x = a.add(4L * i);
            long v = mem.getInt(x) & 0xffffffffL;
            Address va = toAddr(v);
            String extra = "";
            Function f = getFunctionAt(va);
            if (f != null) extra = " fn " + f.getName(true);
            else if (mem.contains(va)) {
                Symbol s = getSymbolAt(va);
                if (s != null) extra = " sym " + s.getName(true);
                String cs = cstr(va);
                if (cs != null) extra += " \"" + cs + "\"";
            }
            w.println("  " + x + ": " + String.format("%08x", v) + extra);
        }
    }

    String cstr(Address a) {
        try {
            StringBuilder sb = new StringBuilder();
            for (int i = 0; i < 80; i++) {
                byte c = currentProgram.getMemory().getByte(a.add(i));
                if (c == 0) break;
                if (c < 0x20 || c > 0x7e) return null;
                sb.append((char) c);
            }
            return sb.length() >= 3 ? sb.toString() : null;
        } catch (Exception e) { return null; }
    }

    // instructions with a memory operand [reg + disp] in functions whose namespace matches the regex
    void disp(String nsRegex, long d) {
        Pattern pat = Pattern.compile(nsRegex);
        int n = 0;
        for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
            if (!pat.matcher(f.getParentNamespace().getName(true)).find()) continue;
            for (Instruction ins : currentProgram.getListing().getInstructions(f.getBody(), true)) {
                for (int op = 0; op < ins.getNumOperands(); op++) {
                    for (Object o : ins.getOpObjects(op)) {
                        if (o instanceof ghidra.program.model.scalar.Scalar && ((ghidra.program.model.scalar.Scalar) o).getUnsignedValue() == d
                            && ins.toString().contains("[")) {
                            w.println("  " + ins.getAddress() + " " + f.getName(true) + "  | " + ins);
                            n++;
                        }
                    }
                }
            }
        }
        w.println("  count=" + n);
    }

    void func(Address a) {
        Function f = getFunctionContaining(a);
        if (f == null) { w.println("  no function"); return; }
        w.println("  " + f.getName(true) + " @" + f.getEntryPoint() + " size=" + f.getBody().getNumAddresses() + " sig=" + f.getSignature());
    }

    void decomp(Address a) {
        if (di == null) {
            di = new DecompInterface();
            di.openProgram(currentProgram);
        }
        Function f = getFunctionContaining(a);
        if (f == null) { w.println("  no function"); return; }
        DecompileResults r = di.decompileFunction(f, 60, monitor);
        if (r.decompileCompleted()) w.println(r.getDecompiledFunction().getC());
        else w.println("  decomp failed: " + r.getErrorMessage());
    }
}
