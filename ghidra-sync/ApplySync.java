// Applies the one names source to a MAIN Ghidra project (ghirdra-projects\LP1|LP2). WRITES TO THE PROJECT: back it up
// first (sync.ps1 does). Never drops a name:
//   functions  merged_<game>.csv kind=function: created if missing; renamed only when the current name is default
//              (FUN_...) or one of ours (has an "LPC..." bookmark). A name someone typed in the GUI or a library name
//              Ghidra found itself is left alone (counted as skipped_foreign).
//   labels     merged_<game>.csv kind=label: added if that name is not at the address yet; made primary only over a
//              default/analysis primary.
//   comments   optional comments_<game>.csv (address,type,text,origin): set only where that comment type is empty or
//              holds an older note of ours ("(read from the code, not checked in the game)" at its end).
//   fields     optional fields_<game>.csv (struct,offset,name,origin): names an existing component of an existing struct
//              when it has no name or a default one (field_0x..). Rows from structure/field_names_<game>.csv also carry
//              type,count,comment: such a field is created in the class struct when its bytes are still undefined, and
//              renamed when it is one of ours (component comment starts with "LPC:"). A field the game itself names,
//              an offset inside the parent class or across another field is never touched (counted, listed in the log).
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
                    if (src != SourceType.DEFAULT && !isOurs(bm, a) && !curNs.startsWith("switchD_")) { fForeign++; continue; }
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
                // one of our own notes that has changed since is replaced; every other comment stays
                String mark = ", not checked in the game)";  // read from the code / only what the code does / automatic, by its slot
                boolean ours = old != null && old.endsWith(mark) && txt.endsWith(mark);
                if (old != null && !old.isEmpty() && (!ours || old.equals(txt))) { cSkip++; continue; }
                if (old != null && !old.isEmpty()) println("LPC_NOTE " + a + "\t" + old.replace("\n", "\\n") + "\t" + txt.replace("\n", "\\n"));
                li.setComment(a, t, txt);
                cSet++;
            }
        }
        int dRen = 0, dSkip = 0, dNew = 0, dSame = 0;
        if (args.length > 2 && !args[2].equals("-") && Files.exists(Paths.get(args[2]))) {
            DataTypeManager dtm = currentProgram.getDataTypeManager();
            List<String> dl = Files.readAllLines(Paths.get(args[2]), StandardCharsets.UTF_8);
            for (int i = 1; i < dl.size(); i++) {
                List<String> c = parse(dl.get(i));
                if (c.size() < 3) continue;
                if (c.size() >= 7 && !c.get(4).isEmpty()) {
                    String res;
                    try { res = typedField(dtm, c); } catch (Exception e) { res = "failed: " + e.getMessage(); }
                    if (res.equals("new")) dNew++;
                    else if (res.equals("renamed")) dRen++;
                    else if (res.equals("same")) dSame++;
                    else { dSkip++; println("LPC_FIELD " + c.get(0) + "+" + c.get(1) + " " + c.get(2) + ": " + res); }
                    continue;
                }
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
            + " comments_set=" + cSet + " comments_skipped=" + cSkip + " fields_new=" + dNew + " fields_same=" + dSame + " fields_named=" + dRen + " fields_skipped=" + dSkip);
    }

    /** one hand-named field: struct (a class, A::B for inner ones), offset, name, origin, type, count, comment */
    String typedField(DataTypeManager dtm, List<String> c) throws Exception {
        Namespace ns = currentProgram.getGlobalNamespace();
        for (String part : c.get(0).split("::")) {
            ns = currentProgram.getSymbolTable().getNamespace(part, ns);
            if (ns == null) return "no such class";
        }
        Structure s = ns instanceof GhidraClass ? VariableUtilities.findExistingClassStruct((GhidraClass) ns, dtm) : null;
        if (s == null) return "class without a struct";
        int off = Integer.decode(c.get(1)), n = c.get(5).isEmpty() ? 1 : Integer.parseInt(c.get(5));
        String name = c.get(2), note = "LPC: " + c.get(6);
        DataType t = fieldType(dtm, c.get(4));
        if (t == null) return "unknown type " + c.get(4);
        if (n > 1) t = new ArrayDataType(t, n, t.getLength());
        int len = t.getLength();
        if (off + len > s.getLength()) return "past the end of the struct";
        DataTypeComponent at = s.getComponentContaining(off);
        if (at != null && at.getOffset() == off && name.equals(at.getFieldName()) && at.getLength() == len) {
            if (note.equals(at.getComment()) && at.getDataType().isEquivalent(t)) return "same";
            if (t instanceof Structure && (at.getComment() == null || !at.getComment().startsWith("LPC: "))) {
                // the game names it, but its class was wrong or missing: only the type changes
                if (at.getDataType().isEquivalent(t)) return "same";
                s.replaceAtOffset(off, t, len, name, at.getComment());
                return "renamed";
            }
            if (at.getComment() == null || !at.getComment().startsWith("LPC: ")) return "the game names it";
        }
        boolean old = false;
        for (DataTypeComponent d : s.getDefinedComponents()) {
            if (d.getOffset() >= off + len || d.getOffset() + d.getLength() <= off) continue;
            boolean ours = d.getComment() != null && d.getComment().startsWith("LPC: ");
            // a part the game names itself, with a wrong (shorter) class: the built-in object takes its place
            if (!ours && c.get(4).startsWith("obj:") && d.getOffset() == off && name.equals(d.getFieldName())) { note = d.getComment(); old = true; continue; }
            if (!ours) return "bytes taken by " + d.getFieldName() + " at 0x" + Integer.toHexString(d.getOffset());
            old = true;
        }
        for (DataTypeComponent d : s.getDefinedComponents())
            if (name.equals(d.getFieldName()) && (d.getOffset() >= off + len || d.getOffset() + d.getLength() <= off))
                return "name already used at 0x" + Integer.toHexString(d.getOffset());
        s.replaceAtOffset(off, t, len, name, note);
        return old ? "renamed" : "new";
    }

    DataType fieldType(DataTypeManager dtm, String t) {
        switch (t) {
            case "u8": return UnsignedCharDataType.dataType;
            case "s8": return SignedCharDataType.dataType;
            case "bool": return BooleanDataType.dataType;
            case "u16": return UnsignedShortDataType.dataType;
            case "s16": return ShortDataType.dataType;
            case "u32": return UnsignedIntegerDataType.dataType;
            case "s32": return IntegerDataType.dataType;
            case "f32": return FloatDataType.dataType;
            case "vec3": return dtm.getDataType("/MT/MtVector3");
            case "vec4": return dtm.getDataType("/MT/MtVector4");
            case "quat": return dtm.getDataType("/MT/MtQuaternion");
            case "ptr": return new PointerDataType(VoidDataType.dataType, dtm);
        }
        boolean built = t.startsWith("obj:");  // object built in, not a pointer to one
        if (!t.startsWith("ptr:") && !built) return null;
        Namespace ns = currentProgram.getGlobalNamespace();
        for (String part : t.substring(4).split("::")) {
            ns = currentProgram.getSymbolTable().getNamespace(part, ns);
            if (ns == null) return built ? null : new PointerDataType(VoidDataType.dataType, dtm);
        }
        Structure s = ns instanceof GhidraClass ? VariableUtilities.findExistingClassStruct((GhidraClass) ns, dtm) : null;
        if (built) return s;
        return new PointerDataType(s == null ? VoidDataType.dataType : s, dtm);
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
