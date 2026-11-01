// Finds indirect calls through a given vtable offset (CALL dword ptr [reg + off]) and prints the immediate values
// pushed in the few instructions before each call. Output may contain disassembly: write it only under work/scratch.
// Args: <out.txt> <hex vtable offset> [<hex offset> ...]
// @category LPC
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.*;
import ghidra.program.model.scalar.Scalar;
import java.io.*;
import java.util.*;

public class FindVCallArgs extends GhidraScript {
    static Long OffsetOf(String s) {  // "... ptr [REG + 0xNN]" -> NN
        int plus = s.indexOf("+ 0x");
        if (!s.contains("ptr [E") || plus < 0 || !s.endsWith("]")) return null;
        try { return Long.parseLong(s.substring(plus + 4, s.length() - 1), 16); } catch (NumberFormatException e) { return null; }
    }
    @Override
    public void run() throws Exception {
        String[] a = getScriptArgs();
        Set<Long> offs = new HashSet<>();
        for (int i = 1; i < a.length; i++) offs.add(Long.parseLong(a[i].replace("0x", ""), 16));
        try (PrintWriter w = new PrintWriter(new FileWriter(a[0]))) {
            Listing listing = currentProgram.getListing();
            InstructionIterator it = listing.getInstructions(true);
            while (it.hasNext() && !monitor.isCancelled()) {
                Instruction ins = it.next();
                if (!ins.getMnemonicString().equals("CALL")) continue;
                // CALL dword ptr [reg + off], or MOV r, dword ptr [reg + off] ... CALL r (VS2008 usually loads first)
                Long off = OffsetOf(ins.toString());
                if (off == null) {
                    String s = ins.toString();
                    if (!s.matches("CALL E[A-Z]X")) continue;
                    String reg = s.substring(5);
                    Instruction q = ins.getPrevious();
                    for (int k = 0; k < 4 && q != null && off == null; k++, q = q.getPrevious()) {
                        String qs = q.toString();
                        if (qs.startsWith("MOV " + reg + ",dword ptr [")) off = OffsetOf(qs.substring(qs.indexOf(',') + 1));
                    }
                }
                if (off == null || !offs.contains(off)) continue;
                List<String> pushes = new ArrayList<>();
                Instruction p = ins.getPrevious();
                for (int k = 0; k < 8 && p != null; k++, p = p.getPrevious()) {
                    if (p.getMnemonicString().equals("PUSH")) pushes.add(p.toString().replace("PUSH ", ""));
                    if (pushes.size() >= 2) break;
                }
                Function f = listing.getFunctionContaining(ins.getAddress());
                w.println(ins.getAddress() + "\t" + (f == null ? "?" : f.getName(true) + "@" + f.getEntryPoint()) + "\t+" +
                          Long.toHexString(off) + "\t" + String.join(" ; ", pushes));
            }
        }
    }
}
