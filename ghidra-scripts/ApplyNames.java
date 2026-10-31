// Applies names from names_to_apply.csv (address,kind,namespace,name,confidence,evidence).
// kind=function: creates the function if missing, renames only if it still has a default name.
// kind=label: primary label in the class namespace.
// Every applied name gets an "LPC" bookmark carrying confidence + evidence, so our names are traceable.
// WRITES TO THE PROJECT. Args: <names.csv>
// @category LPC
import ghidra.app.cmd.function.CreateFunctionCmd;
import ghidra.app.script.GhidraScript;
import ghidra.app.util.NamespaceUtils;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.nio.file.*;
import java.util.*;

public class ApplyNames extends GhidraScript {
    @Override
    public void run() throws Exception {
        List<String> lines = Files.readAllLines(Paths.get(getScriptArgs()[0]));
        SymbolTable st = currentProgram.getSymbolTable();
        FunctionManager fm = currentProgram.getFunctionManager();
        BookmarkManager bm = currentProgram.getBookmarkManager();
        Map<String, Namespace> nsCache = new HashMap<>();
        int fn = 0, lab = 0, created = 0, skipped = 0, failed = 0;
        for (int i = 1; i < lines.size(); i++) {
            List<String> c = parse(lines.get(i));
            if (c.size() < 6) continue;
            Address a = toAddr(Long.decode(c.get(0)));
            String kind = c.get(1), ns = c.get(2), name = c.get(3), conf = c.get(4), ev = c.get(5);
            try {
                Namespace n = nsCache.get(ns);
                if (n == null) {
                    // MT names use "::" for nested classes; create a class at the leaf, namespaces above
                    n = NamespaceUtils.createNamespaceHierarchy(ns, null, currentProgram, SourceType.USER_DEFINED);
                    nsCache.put(ns, n);
                }
                if (kind.equals("function")) {
                    Function f = fm.getFunctionAt(a);
                    if (f == null) {
                        if (getInstructionAt(a) == null) disassemble(a);
                        if (new CreateFunctionCmd(a).applyTo(currentProgram, monitor)) created++;
                        f = fm.getFunctionAt(a);
                    }
                    if (f == null) { failed++; continue; }
                    // never overwrite a real name unless it is one we applied earlier (re-runs)
                    if (f.getSymbol().getSource() != SourceType.DEFAULT && !isOurs(bm, a)) { skipped++; continue; }
                    f.setParentNamespace(n);
                    f.setName(name, SourceType.USER_DEFINED);
                    fn++;
                } else {
                    Symbol s = st.createLabel(a, name, n, SourceType.USER_DEFINED);
                    s.setPrimary();
                    lab++;
                }
                bm.setBookmark(a, BookmarkType.INFO, "LPC MT DTI", conf + ": " + ev);
            } catch (Exception e) {
                failed++;
                if (failed < 20) println("fail " + c.get(0) + " " + ns + "::" + name + " " + e.getMessage());
            }
        }
        // prune names from earlier runs that the current list no longer contains
        Set<Address> listed = new HashSet<>();
        Set<String> listedLabels = new HashSet<>();
        for (int i = 1; i < lines.size(); i++) {
            List<String> c = parse(lines.get(i));
            if (c.size() < 6) continue;
            Address a = toAddr(Long.decode(c.get(0)));
            listed.add(a);
            if (c.get(1).equals("label")) listedLabels.add(a + "|" + c.get(2) + "::" + c.get(3));
        }
        int prunedF = 0, prunedL = 0;
        List<Bookmark> stale = new ArrayList<>();
        Iterator<Bookmark> it = bm.getBookmarksIterator("Info");
        while (it.hasNext()) {
            Bookmark b = it.next();
            if (b.getCategory().equals("LPC MT DTI") && !listed.contains(b.getAddress())) stale.add(b);
        }
        for (Bookmark b : stale) {
            Address a = b.getAddress();
            Function f = fm.getFunctionAt(a);
            if (f != null && f.getSymbol().getSource() == SourceType.USER_DEFINED) {
                f.setParentNamespace(currentProgram.getGlobalNamespace());
                f.setName(null, SourceType.DEFAULT);
                prunedF++;
            }
            bm.removeBookmark(b);
        }
        // stale vtable/DTI labels: our label names at an address the list now gives to another class
        for (Address a : listed) {
            for (Symbol s : st.getSymbols(a)) {
                if (s.getSymbolType() != SymbolType.LABEL || s.getSource() != SourceType.USER_DEFINED) continue;
                if (!(s.getName().equals("vftable") || s.getName().equals("DTI"))) continue;
                if (!listedLabels.contains(a + "|" + s.getName(true))) { s.delete(); prunedL++; }
            }
        }
        println("LPC_DONE functions=" + fn + " labels=" + lab + " created=" + created + " skipped=" + skipped + " failed=" + failed
            + " pruned_functions=" + prunedF + " pruned_labels=" + prunedL);
    }

    boolean isOurs(BookmarkManager bm, Address a) {
        for (Bookmark b : bm.getBookmarks(a)) if (b.getCategory().startsWith("LPC")) return true;
        return false;
    }

    static List<String> parse(String line) {
        List<String> out = new ArrayList<>();
        StringBuilder sb = new StringBuilder();
        boolean q = false;
        for (int i = 0; i < line.length(); i++) {
            char ch = line.charAt(i);
            if (q) {
                if (ch == '"') {
                    if (i + 1 < line.length() && line.charAt(i + 1) == '"') { sb.append('"'); i++; }
                    else q = false;
                } else sb.append(ch);
            } else if (ch == '"') q = true;
            else if (ch == ',') { out.add(sb.toString()); sb.setLength(0); }
            else sb.append(ch);
        }
        out.add(sb.toString());
        return out;
    }
}
