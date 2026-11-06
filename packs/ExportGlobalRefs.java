// Read-only: for every named global (label g_*, and every label listed in the args file) export which functions
// reference it, so classify.py can put a function into the system whose singleton it touches (g_sCamera -> Camera).
// Output rows: <global addr>\t<global name>\t<function entry>\t<ref type>
// Args: <out.tsv> [extra_addresses.txt]
// @category LPC
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.util.*;

public class ExportGlobalRefs extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        SymbolTable st = currentProgram.getSymbolTable();
        ReferenceManager rm = currentProgram.getReferenceManager();
        FunctionManager fm = currentProgram.getFunctionManager();
        Map<Address, String> globals = new LinkedHashMap<>();
        SymbolIterator it = st.getAllSymbols(false);
        while (it.hasNext()) {
            Symbol s = it.next();
            if (s.getSymbolType() == SymbolType.LABEL && s.getSource() == SourceType.USER_DEFINED && s.getName().startsWith("g_")
                    && s.getAddress().isMemoryAddress())
                globals.put(s.getAddress(), s.getName());
        }
        if (args.length > 1 && Files.exists(Paths.get(args[1]))) {
            for (String l : Files.readAllLines(Paths.get(args[1]))) {
                String[] c = l.trim().split("\\s+", 2);
                if (c.length == 0 || c[0].isEmpty()) continue;
                Address a = toAddr(Long.decode(c[0]));
                globals.putIfAbsent(a, c.length > 1 ? c[1] : c[0]);
            }
        }
        int n = 0;
        try (PrintWriter w = new PrintWriter(new BufferedWriter(new OutputStreamWriter(new FileOutputStream(args[0]), StandardCharsets.UTF_8)))) {
            for (Map.Entry<Address, String> e : globals.entrySet()) {
                Set<Address> seen = new HashSet<>();
                for (Reference r : rm.getReferencesTo(e.getKey())) {
                    Function f = fm.getFunctionContaining(r.getFromAddress());
                    if (f == null || !seen.add(f.getEntryPoint())) continue;
                    w.println(e.getKey() + "\t" + e.getValue() + "\t" + f.getEntryPoint() + "\t" + r.getReferenceType());
                    n++;
                }
                monitor.checkCancelled();
            }
        }
        println("LPC_REFS globals=" + globals.size() + " refs=" + n);
    }
}
