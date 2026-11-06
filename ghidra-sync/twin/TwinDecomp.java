// Twin: decompile a list of functions to text files for hand-checking matches (output stays in work\scratch\twin\,
// never in git). Read-only (run with -readOnly -noanalysis).
// Args: <addr_list.txt (one 0x... per line)> <outdir>
// @category LPC
import ghidra.app.decompiler.*;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.*;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;

public class TwinDecomp extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] a = getScriptArgs();
        File outdir = new File(a[1]);
        outdir.mkdirs();
        DecompInterface di = new DecompInterface();
        di.openProgram(currentProgram);
        int n = 0;
        for (String line : Files.readAllLines(Paths.get(a[0]))) {
            line = line.trim();
            if (line.isEmpty()) continue;
            Function f = getFunctionAt(toAddr(Long.parseLong(line.substring(2), 16)));
            if (f == null) continue;
            DecompileResults r = di.decompileFunction(f, 60, monitor);
            String c = (r != null && r.decompileCompleted()) ? r.getDecompiledFunction().getC() : "// decompile failed\n";
            try (Writer w = new OutputStreamWriter(new FileOutputStream(new File(outdir, line.toLowerCase() + ".c")), StandardCharsets.UTF_8)) {
                w.write(c);
            }
            n++;
        }
        di.dispose();
        println("LPC_TWIN_DECOMP " + n);
    }
}
