// Lists instructions whose operands use given displacement/scalar values (e.g. a struct field offset), with the
// containing function. Output may contain disassembly: write it only under work/scratch (gitignored).
// Args: <out.txt> <hex value> [<hex value> ...]
// @category LPC
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.*;
import ghidra.program.model.scalar.Scalar;
import java.io.*;
import java.util.*;

public class FindOffset extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] a = getScriptArgs();
        Set<Long> want = new HashSet<>();
        for (int i = 1; i < a.length; i++) want.add(Long.parseLong(a[i].replace("0x", ""), 16));
        try (PrintWriter w = new PrintWriter(new FileWriter(a[0]))) {
            Listing listing = currentProgram.getListing();
            InstructionIterator it = listing.getInstructions(true);
            while (it.hasNext() && !monitor.isCancelled()) {
                Instruction ins = it.next();
                boolean hit = false;
                for (int op = 0; op < ins.getNumOperands() && !hit; op++) {
                    for (Object o : ins.getOpObjects(op)) {
                        if (o instanceof Scalar && want.contains(((Scalar) o).getUnsignedValue())) { hit = true; break; }
                    }
                }
                if (!hit) continue;
                Function f = listing.getFunctionContaining(ins.getAddress());
                w.println(ins.getAddress() + "\t" + (f == null ? "?" : f.getName(true) + "@" + f.getEntryPoint()) + "\t" + ins);
            }
        }
    }
}
