// Lists every direct CALL to the given function addresses with the immediates/registers pushed in the few
// instructions before it (nearest push first = first argument). Output may contain disassembly: work/scratch only.
// Args: <out.txt> <hex address> [<hex address> ...]
// @category LPC
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.*;
import java.io.*;
import java.util.*;

public class FindCallArgs extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] a = getScriptArgs();
        Set<String> targets = new HashSet<>();
        for (int i = 1; i < a.length; i++)  // Ghidra prints call targets as 8 hex digits: "CALL 0x00901c60"
            targets.add(String.format("CALL 0x%08x", Long.parseLong(a[i].replace("0x", ""), 16)));
        try (PrintWriter w = new PrintWriter(new FileWriter(a[0]))) {
            Listing listing = currentProgram.getListing();
            InstructionIterator it = listing.getInstructions(true);
            while (it.hasNext() && !monitor.isCancelled()) {
                Instruction ins = it.next();
                String s = ins.toString();
                if (!targets.contains(s)) continue;
                List<String> pushes = new ArrayList<>();
                Instruction p = ins.getPrevious();
                for (int k = 0; k < 10 && p != null && pushes.size() < 3; k++, p = p.getPrevious()) {
                    if (p.getMnemonicString().equals("PUSH")) pushes.add(p.toString().replace("PUSH ", ""));
                    if (p.getMnemonicString().equals("CALL")) break;
                }
                Function f = listing.getFunctionContaining(ins.getAddress());
                w.println(ins.getAddress() + "\t" + (f == null ? "?" : f.getName(true) + "@" + f.getEntryPoint()) + "\t" +
                          s.substring(5) + "\t" + String.join(" ; ", pushes));
            }
        }
    }
}
