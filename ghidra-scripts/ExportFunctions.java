// Exports every function to a CSV: address, size, name, caller/callee counts,
// referenced strings, plus a few fields used later for library classification.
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

public class ExportFunctions extends GhidraScript {
    static final int MAX_STRINGS = 24;
    static final int MAX_STRLEN = 96;

    Memory mem;
    BookmarkManager bm;

    @Override
    public void run() throws Exception {
        String out = getScriptArgs()[0];
        mem = currentProgram.getMemory();
        bm = currentProgram.getBookmarkManager();
        Listing listing = currentProgram.getListing();
        ReferenceManager rm = currentProgram.getReferenceManager();
        FunctionManager fm = currentProgram.getFunctionManager();

        String callsOut = getScriptArgs().length > 1 ? getScriptArgs()[1] : null;
        PrintWriter cw = callsOut == null ? null : new PrintWriter(new OutputStreamWriter(new FileOutputStream(callsOut), StandardCharsets.UTF_8));
        if (cw != null) cw.println("caller,callee,callee_name");
        try (PrintWriter w = new PrintWriter(new OutputStreamWriter(new FileOutputStream(out), StandardCharsets.UTF_8))) {
            w.println("address,size,name,namespace,source,thunk,callers,callees,data_refs_to,bookmarks,strings");
            int n = 0;
            for (Function f : fm.getFunctions(true)) {
                if (monitor.isCancelled()) break;
                Address entry = f.getEntryPoint();
                long size = f.getBody().getNumAddresses();
                int callers = f.getCallingFunctions(monitor).size();
                Set<Function> calledSet = f.getCalledFunctions(monitor);
                int callees = calledSet.size();
                if (cw != null) {
                    for (Function c : calledSet) {
                        String cn = c.isExternal() ? c.getParentNamespace().getName() + "!" + c.getName() : c.getName(true);
                        if (c.isThunk() && c.getThunkedFunction(true) != null && c.getThunkedFunction(true).isExternal()) {
                            Function t = c.getThunkedFunction(true);
                            cn = t.getParentNamespace().getName() + "!" + t.getName();
                        }
                        cw.println("0x" + entry + ",0x" + c.getEntryPoint() + "," + csv(cn));
                    }
                }

                // references to the entry that come from data (vtables, tables)
                int dataRefs = 0;
                for (Reference r : rm.getReferencesTo(entry)) {
                    if (listing.getInstructionAt(r.getFromAddress()) == null) dataRefs++;
                }

                LinkedHashSet<String> strs = new LinkedHashSet<>();
                for (Instruction ins : listing.getInstructions(f.getBody(), true)) {
                    for (Reference r : ins.getReferencesFrom()) {
                        if (strs.size() >= MAX_STRINGS) break;
                        Address to = r.getToAddress();
                        if (!to.isMemoryAddress()) continue;
                        String s = stringAt(to);
                        if (s == null) {
                            // one level of indirection: pointer to a string
                            try {
                                MemoryBlock b = mem.getBlock(to);
                                if (b != null && !b.isExecute()) {
                                    long p = mem.getInt(to) & 0xffffffffL;
                                    Address pa = to.getNewAddress(p);
                                    if (mem.contains(pa)) s = stringAt(pa);
                                }
                            } catch (Exception e) { /* ignore */ }
                        }
                        if (s != null) strs.add(s);
                    }
                }

                TreeSet<String> bms = new TreeSet<>();
                Iterator<Bookmark> it = bm.getBookmarksIterator(entry, true);
                while (it.hasNext()) {
                    Bookmark b = it.next();
                    if (!b.getAddress().equals(entry)) break;
                    bms.add(b.getTypeString() + ":" + b.getCategory());
                }

                w.println(String.join(",",
                    "0x" + entry.toString(),
                    Long.toString(size),
                    csv(f.getName()),
                    csv(f.getParentNamespace().isGlobal() ? "" : f.getParentNamespace().getName(true)),
                    f.getSymbol().getSource().toString(),
                    f.isThunk() ? "1" : "0",
                    Integer.toString(callers),
                    Integer.toString(callees),
                    Integer.toString(dataRefs),
                    csv(String.join(";", bms)),
                    csv(String.join(" | ", strs))));
                if (++n % 5000 == 0) println("LPC_PROGRESS " + n);
            }
            println("LPC_DONE functions=" + n);
        } finally {
            if (cw != null) cw.close();
        }
    }

    String stringAt(Address a) {
        Data d = getDataAt(a);
        if (d != null && d.hasStringValue()) {
            Object v = d.getValue();
            return v == null ? null : clean(v.toString());
        }
        MemoryBlock b = mem.getBlock(a);
        if (b == null || b.isExecute()) return null;
        // heuristic C string, ASCII, >= 4 printable chars
        StringBuilder sb = new StringBuilder();
        try {
            for (int i = 0; i < 200; i++) {
                byte c = mem.getByte(a.add(i));
                if (c == 0) break;
                if (c < 0x20 || c > 0x7e) { if (c != '\t' && c != '\n' && c != '\r') return null; }
                sb.append((char) c);
            }
        } catch (Exception e) { return null; }
        if (sb.length() < 4) return null;
        return clean(sb.toString());
    }

    static String clean(String s) {
        s = s.replace('\n', ' ').replace('\r', ' ').replace('|', '/');
        if (s.length() > MAX_STRLEN) s = s.substring(0, MAX_STRLEN);
        return s;
    }

    static String csv(String s) {
        if (s == null) return "";
        if (s.contains(",") || s.contains("\"") || s.contains("\n")) return "\"" + s.replace("\"", "\"\"") + "\"";
        return s;
    }
}
