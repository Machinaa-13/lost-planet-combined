// Read-only: decompile a list of functions into one .c file each (plus index.tsv). Used by pack.ps1.
// OUTPUT IS DECOMPILED CAPCOM CODE: only ever write it under work\scratch\<teammate>\ (gitignored), never into git or notes.
// Args: <addresses.txt (one 0x... per line, optional name after a tab)> <out dir>
// @category LPC
import ghidra.app.decompiler.*;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.*;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.util.*;

public class DecompilePack extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        List<String> lines = Files.readAllLines(Paths.get(args[0]), StandardCharsets.UTF_8);
        File out = new File(args[1]);
        out.mkdirs();
        DecompInterface di = new DecompInterface();
        DecompileOptions opt = new DecompileOptions();
        di.setOptions(opt);
        di.toggleCCode(true);
        di.toggleSyntaxTree(false);
        di.setSimplificationStyle("decompile");
        di.openProgram(currentProgram);
        FunctionManager fm = currentProgram.getFunctionManager();
        int ok = 0, fail = 0;
        try (PrintWriter idx = new PrintWriter(new OutputStreamWriter(new FileOutputStream(new File(out, "index.tsv")), StandardCharsets.UTF_8))) {
            idx.println("address\tname\tfile\tstatus");
            for (String l : lines) {
                l = l.replace("\uFEFF", "").trim();
                if (l.isEmpty() || l.startsWith("#")) continue;
                String a = l.split("\t")[0];
                Function f = fm.getFunctionAt(toAddr(Long.decode(a)));
                if (f == null) { idx.println(a + "\t\t\tno function"); fail++; continue; }
                String name = f.getName(true);
                String file = String.format("%08x_%s.c", f.getEntryPoint().getOffset(), name.replaceAll("[^A-Za-z0-9_]+", "_"));
                if (file.length() > 120) file = file.substring(0, 116) + ".c";
                DecompileResults r = di.decompileFunction(f, 60, monitor);
                if (r.decompileCompleted()) {
                    try (PrintWriter w = new PrintWriter(new OutputStreamWriter(new FileOutputStream(new File(out, file)), StandardCharsets.UTF_8))) {
                        w.println("// " + name + " @ " + f.getEntryPoint() + "  (main project, read-only; scratch only, never commit)");
                        w.print(r.getDecompiledFunction().getC());
                    }
                    idx.println(a + "\t" + name + "\t" + file + "\tok");
                    ok++;
                } else {
                    idx.println(a + "\t" + name + "\t\t" + r.getErrorMessage());
                    fail++;
                }
                monitor.checkCancelled();
            }
        }
        di.dispose();
        println("LPC_DECOMP ok=" + ok + " failed=" + fail);
    }
}
