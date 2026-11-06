// Applies the one names source to a MAIN Ghidra project (ghirdra-projects\LP1|LP2). WRITES TO THE PROJECT: back it up
// first (sync.ps1 does). Never drops a name:
//   functions  merged_<game>.csv kind=function: created if missing; renamed only when the current name is default
//              (FUN_...) or one of ours (has an "LPC..." bookmark). A name someone typed in the GUI or a library name
//              Ghidra found itself is left alone (counted as skipped_foreign).
//   labels     merged_<game>.csv kind=label: added if that name is not at the address yet; made primary only over a
//              default/analysis primary.
//   comments   optional comments_<game>.csv (address,type,text,origin): set only where that comment type is empty.
//   fields     optional fields_<game>.csv (struct,offset,name,origin): names an existing component of an existing struct
//              when it has no name or a default one (field_0x..).
// Every applied name gets an "LPC sync" bookmark (origin, confidence, evidence). No pruning.
// Args: <merged.csv> [comments.csv|-] [fields.csv|-]
// @category LPC
import ghidra.app.cmd.function.CreateFunctionCmd;
import ghidra.app.script.GhidraScript;
import ghidra.app.util.NamespaceUtils;
import ghidra.program.model.address.*;
import ghidra.program.model.data.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.util.*;

public class ApplySync extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        SymbolTable st = currentProgram.getSymbolTable();
        FunctionManager fm = currentProgram.getFunctionManager();
        BookmarkManager bm = currentProgram.getBookmarkManager();
        Map<String, Namespace> nsCache = new HashMap<>();
        int fRen = 0, fThunk = 0, fSame = 0, fCreated = 0, fForeign = 0, fFail = 0, lAdd = 0, lSame = 0, lFail = 0;
        List<String> lines = Files.readAllLines(Paths.get(args[0]), StandardCharsets.UTF_8);
        // header: address,kind,namespace,name,origin,confidence,evidence
        for (int i = 1; i < lines.size(); i++) {
            List<String> c = parse(lines.get(i));
            if (c.size() < 7) continue;
            if ((i & 0x3FF) == 0) monitor.checkCancelled();
            Address a = toAddr(Long.decode(c.get(0)));
            String kind = c.get(1), ns = c.get(2), name = c.get(3), note = c.get(4) + " " + c.get(5) + ": " + c.get(6);
            try {
                Namespace n = ns.isEmpty() ? currentProgram.getGlobalNamespace() : nsCache.get(ns);
                if (n == null) {
                    n = NamespaceUtils.createNamespaceHierarchy(ns, null, currentProgram, SourceType.USER_DEFINED);
                    nsCache.put(ns, n);
                }
                if (kind.equals("function")) {
                    Function f = fm.getFunctionAt(a);
                    if (f == null) {
                        if (getInstructionAt(a) == null) disassemble(a);
                        if (new CreateFunctionCmd(a).applyTo(currentProgram, monitor)) fCreated++;
                        f = fm.getFunctionAt(a);
                    }
                    if (f == null) { fFail++; continue; }
                    if (f.isThunk()) { fThunk++; continue; }  // a thunk shows its target's name; rename the target instead
                    Namespace cur = f.getParentNamespace();
                    String curNs = (cur == null || cur.isGlobal()) ? "" : cur.getName(true);
                    if (f.getName().equals(name) && curNs.equals(ns)) { fSame++; continue; }
                    SourceType src = f.getSymbol().getSource();
                    if (src != SourceType.DEFAULT && !isOurs(bm, a)) { fForeign++; continue; }
                    f.setParentNamespace(n);
                    f.setName(name, SourceType.USER_DEFINED);
                    bm.setBookmark(a, BookmarkType.INFO, "LPC sync", note);
                    fRen++;
                } else {
                    boolean have = false;
                    for (Symbol s : st.getSymbols(a)) {
                        if (s.getName().equals(name) && s.getParentNamespace().equals(n)) { have = true; break; }
                    }
                    if (have) { lSame++; continue; }
                    Symbol s = st.createLabel(a, name, n, SourceType.USER_DEFINED);
                    Symbol p = st.getPrimarySymbol(a);
                    if (p != null && p != s && p.getSymbolType() == SymbolType.LABEL
                            && (p.getSource() == SourceType.DEFAULT || p.getSource() == SourceType.ANALYSIS)) {
                        try { s.setPrimary(); } catch (Exception e) { }
                    }
                    bm.setBookmark(a, BookmarkType.INFO, "LPC sync", note);
                    lAdd++;
                }
            } catch (Exception e) {
                if (kind.equals("function")) fFail++; else lFail++;
                if (fFail + lFail < 20) println("fail " + c.get(0) + " " + ns + "::" + name + " " + e.getMessage());
            }
        }
        int cSet = 0, cSkip = 0;
        if (args.length > 1 && !args[1].equals("-") && Files.exists(Paths.get(args[1]))) {
            Listing li = currentProgram.getListing();
            List<String> cl = Files.readAllLines(Paths.get(args[1]), StandardCharsets.UTF_8);
            for (int i = 1; i < cl.size(); i++) {
                List<String> c = parse(cl.get(i));
                if (c.size() < 3) continue;
                Address a = toAddr(Long.decode(c.get(0)));
                CommentType t = switch (c.get(1)) {
                    case "plate" -> CommentType.PLATE; case "pre" -> CommentType.PRE; case "post" -> CommentType.POST;
                    case "eol" -> CommentType.EOL; default -> CommentType.REPEATABLE; };
                String txt = c.get(2).replace("\\n", "\n").replace("\\t", "\t").replace("\\\\", "\\");
                String old = li.getComment(t, a);
                if (old != null && !old.isEmpty()) { cSkip++; continue; }
                li.setComment(a, t, txt);
                cSet++;
            }
        }
        int dRen = 0, dSkip = 0;
        if (args.length > 2 && !args[2].equals("-") && Files.exists(Paths.get(args[2]))) {
            DataTypeManager dtm = currentProgram.getDataTypeManager();
            List<String> dl = Files.readAllLines(Paths.get(args[2]), StandardCharsets.UTF_8);
            for (int i = 1; i < dl.size(); i++) {
                List<String> c = parse(dl.get(i));
                if (c.size() < 3) continue;
                DataType dt = dtm.getDataType(c.get(0));
                if (!(dt instanceof Structure)) { dSkip++; continue; }
                DataTypeComponent comp = ((Structure) dt).getComponentAt(Integer.decode(c.get(1)));
                if (comp == null || comp.getOffset() != Integer.decode(c.get(1))) { dSkip++; continue; }
                String fnm = comp.getFieldName();
                if (fnm != null && !fnm.isEmpty() && !fnm.startsWith("field_0x") && !fnm.startsWith("field" + "_")) { dSkip++; continue; }
                try { comp.setFieldName(c.get(2)); dRen++; } catch (Exception e) { dSkip++; }
            }
        }
        println("LPC_SYNC functions_renamed=" + fRen + " functions_same=" + fSame + " functions_thunk=" + fThunk + " functions_created=" + fCreated
            + " functions_skipped_foreign=" + fForeign + " functions_failed=" + fFail
            + " labels_added=" + lAdd + " labels_same=" + lSame + " labels_failed=" + lFail
            + " comments_set=" + cSet + " comments_skipped=" + cSkip + " fields_named=" + dRen + " fields_skipped=" + dSkip);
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
