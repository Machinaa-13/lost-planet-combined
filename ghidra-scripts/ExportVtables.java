// Exports vtable candidates: runs of pointers to function entries in non-executable
// blocks, split wherever something references the run (a ctor storing the vtable)
// or a label sits. Also writes RTTI class names where Ghidra's RTTI analyzer found them.
// Args: <out.csv>
// @category LPC
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.mem.*;
import ghidra.program.model.symbol.*;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.util.*;

public class ExportVtables extends GhidraScript {
    @Override
    public void run() throws Exception {
        String out = getScriptArgs()[0];
        Memory mem = currentProgram.getMemory();
        FunctionManager fm = currentProgram.getFunctionManager();
        ReferenceManager rm = currentProgram.getReferenceManager();
        SymbolTable st = currentProgram.getSymbolTable();
        Listing listing = currentProgram.getListing();

        try (PrintWriter w = new PrintWriter(new OutputStreamWriter(new FileOutputStream(out), StandardCharsets.UTF_8))) {
            w.println("vtable,label,slots,code_refs,data_refs,col,entries");
            int n = 0;
            for (MemoryBlock b : mem.getBlocks()) {
                if (b.isExecute() || !b.isInitialized()) continue;
                Address a = b.getStart();
                long end = b.getEnd().getOffset();
                // align
                while (a.getOffset() % 4 != 0) a = a.add(1);
                List<Address> run = new ArrayList<>();
                Address runStart = null;
                while (a.getOffset() + 3 <= end) {
                    if (monitor.isCancelled()) return;
                    Function f = null;
                    try {
                        long v = mem.getInt(a) & 0xffffffffL;
                        Address va = a.getNewAddress(v);
                        f = fm.getFunctionAt(va);
                    } catch (Exception e) { f = null; }
                    boolean boundary = runStart != null && (rm.getReferenceCountTo(a) > 0 || st.getPrimarySymbol(a) != null && st.getPrimarySymbol(a).getSource() != SourceType.DEFAULT);
                    if (f == null || boundary) {
                        if (runStart != null && run.size() >= 1) { emit(w, runStart, run, rm, st, listing, mem); n++; }
                        run.clear(); runStart = null;
                    }
                    if (f != null) {
                        if (runStart == null) runStart = a;
                        run.add(f.getEntryPoint());
                    }
                    a = a.add(4);
                }
                if (runStart != null) { emit(w, runStart, run, rm, st, listing, mem); n++; }
            }
            println("LPC_DONE vtables=" + n);
        }
    }

    void emit(PrintWriter w, Address start, List<Address> run, ReferenceManager rm, SymbolTable st, Listing listing, Memory mem) {
        int code = 0, data = 0;
        for (Reference r : rm.getReferencesTo(start)) {
            if (listing.getInstructionAt(r.getFromAddress()) != null) code++; else data++;
        }
        // Only keep runs that something points at, or that have >= 3 slots
        if (code + data == 0 && run.size() < 3) return;
        Symbol s = st.getPrimarySymbol(start);
        String label = s == null ? "" : s.getName(true);
        // RTTI Complete Object Locator pointer sits right before an MSVC vtable
        // MSVC x86: vtable[-1] -> COL {sig, offset, cdOffset, pTypeDescriptor, pHierarchy};
        // TypeDescriptor {pVFTable, spare, char name[] ".?AV...@@"}
        String col = "";
        try {
            long colp = mem.getInt(start.subtract(4)) & 0xffffffffL;
            Address ca = start.getNewAddress(colp);
            if (mem.contains(ca) && !mem.getBlock(ca).isExecute() && mem.getInt(ca) == 0) {
                long tdp = mem.getInt(ca.add(12)) & 0xffffffffL;
                Address td = start.getNewAddress(tdp);
                if (mem.contains(td)) {
                    StringBuilder sb = new StringBuilder();
                    for (int i = 0; i < 160; i++) {
                        byte c = mem.getByte(td.add(8 + i));
                        if (c == 0) break;
                        sb.append((char) c);
                    }
                    String nm = sb.toString();
                    if (nm.startsWith(".?A")) {
                        int off = mem.getInt(ca.add(4));
                        col = nm.substring(4).replaceAll("@@$", "") + (off != 0 ? "+" + off : "");
                    }
                }
            }
        } catch (Exception e) { /* not RTTI */ }
        StringBuilder sb = new StringBuilder();
        for (Address e : run) { if (sb.length() > 0) sb.append(' '); sb.append("0x").append(e); }
        w.println("0x" + start + "," + csv(label) + "," + run.size() + "," + code + "," + data + "," + csv(col) + "," + sb);
    }

    static String csv(String s) {
        if (s.contains(",") || s.contains("\"")) return "\"" + s.replace("\"", "\"\"") + "\"";
        return s;
    }
}
