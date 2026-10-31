// Job 02 steps 2-3: MT core types (MtDTI, MtProperty, MtPropertyList, MtAllocator), core API names and
// signatures (core_api.tsv), singleton globals (singletons.csv), and MtDTI typing of every <Class>::DTI.
// WRITES TO THE PROJECT. Args: <core_api.tsv> <singletons.csv> <dti.csv> <report.txt>
// @category LPC
import ghidra.app.cmd.function.ApplyFunctionSignatureCmd;
import ghidra.app.cmd.function.CreateFunctionCmd;
import ghidra.app.script.GhidraScript;
import ghidra.app.util.NamespaceUtils;
import ghidra.program.model.address.*;
import ghidra.program.model.data.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import ghidra.program.model.util.*;
import ghidra.program.model.pcode.*;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.util.*;

public class ApplyGlobals extends GhidraScript {
    DataTypeManager dtm;
    CategoryPath MT = new CategoryPath("/MT");
    Map<String, DataType> mt = new HashMap<>();
    PrintWriter rep;
    int ok = 0, fail = 0;

    @Override
    public void run() throws Exception {
        String[] a = getScriptArgs();
        dtm = currentProgram.getDataTypeManager();
        rep = new PrintWriter(new OutputStreamWriter(new FileOutputStream(a[3]), StandardCharsets.UTF_8));
        makeCoreTypes();

        // core API
        for (String line : Files.readAllLines(Paths.get(a[0]), StandardCharsets.UTF_8)) {
            if (line.startsWith("#") || line.isBlank()) continue;
            String[] p = line.split("\t", -1);
            Address ad = toAddr(Long.decode(p[1]));
            try {
                Namespace ns = p[2].isEmpty() ? currentProgram.getGlobalNamespace() : classNs(p[2]);
                if (p[0].equals("F")) {
                    Function f = getFunctionAt(ad);
                    if (f == null) { disassemble(ad); new CreateFunctionCmd(ad).applyTo(currentProgram, monitor); f = getFunctionAt(ad); }
                    f.setParentNamespace(ns);
                    f.setName(p[3], SourceType.USER_DEFINED);
                    applySig(f, p[4]);
                    setPlateComment(ad, "LPC job 02: " + p[5]);
                } else if (p[0].equals("L")) {
                    currentProgram.getSymbolTable().createLabel(ad, p[3], ns, SourceType.USER_DEFINED).setPrimary();
                } else {
                    DataType dt = type(p[4]);
                    clearListing(ad, ad.add(dt.getLength() - 1));
                    createData(ad, dt);
                    currentProgram.getSymbolTable().createLabel(ad, p[3], ns, SourceType.USER_DEFINED).setPrimary();
                    setEOLComment(ad, p[5]);
                }
                bookmark(ad, p[5]);
                ok++;
            } catch (Exception e) { fail++; rep.println("core fail " + line.split("\t")[1] + " " + p[3] + ": " + e); }
        }
        // singletons
        List<String> sl = Files.readAllLines(Paths.get(a[1]), StandardCharsets.UTF_8);
        String[] sh = sl.get(0).split(",");
        int sing = 0;
        for (int i = 1; i < sl.size(); i++) {
            String[] c = sl.get(i).split(",", -1);
            Map<String, String> r = new HashMap<>();
            for (int k = 0; k < sh.length; k++) r.put(sh[k], c[k]);
            Address ad = toAddr(Long.decode(r.get("global")));
            try {
                DataType dt = type(r.get("type"));
                clearListing(ad, ad.add(3));
                createData(ad, dt);
                // drop labels from earlier runs of this script, then set the current name
                for (Symbol s : currentProgram.getSymbolTable().getSymbols(ad))
                    if (s.getSource() == SourceType.USER_DEFINED && s.getName().startsWith("g_") && !s.getName().equals(r.get("name"))) s.delete();
                currentProgram.getSymbolTable().createLabel(ad, r.get("name"), SourceType.USER_DEFINED).setPrimary();
                String ev = "singleton of " + r.get("owner") + " (instance " + r.get("instance") + "); evidence " + r.get("evidence")
                    + " [E=emulated newInstance, S=ctor store, D=dtor clear, H=single concrete subclass]; " + r.get("confidence");
                setEOLComment(ad, ev);
                bookmark(ad, ev);
                sing++;
            } catch (Exception e) { fail++; rep.println("singleton fail " + r.get("global") + " " + r.get("name") + ": " + e); }
        }
        // every <Class>::DTI becomes a typed MtDTI
        List<String> dl = Files.readAllLines(Paths.get(a[2]), StandardCharsets.UTF_8);
        int typed = 0;
        for (int i = 1; i < dl.size(); i++) {
            Address ad = toAddr(Long.decode(dl.get(i).split(",")[0]));
            try { clearListing(ad, ad.add(0x1f)); createData(ad, mt.get("MtDTI")); typed++; } catch (Exception e) { fail++; }
        }
        // read counts for the report
        for (int i = 1; i < sl.size(); i++) {
            String[] c = sl.get(i).split(",", -1);
            Address ad = toAddr(Long.decode(c[0]));
            int n = 0;
            for (Reference r : getReferencesTo(ad)) n++;
            rep.println("refs " + c[0] + " " + c[1] + " " + n);
        }
        rep.println("core_ok=" + ok + " singletons=" + sing + " dti_typed=" + typed + " fail=" + fail);
        rep.close();
        println("LPC_DONE core=" + ok + " singletons=" + sing + " dti=" + typed + " fail=" + fail);
    }

    void bookmark(Address ad, String ev) {
        currentProgram.getBookmarkManager().setBookmark(ad, BookmarkType.INFO, "LPC job02", ev.length() > 200 ? ev.substring(0, 200) : ev);
    }

    Namespace classNs(String path) throws Exception {
        Namespace ns = NamespaceUtils.createNamespaceHierarchy(path, null, currentProgram, SourceType.USER_DEFINED);
        return ns instanceof GhidraClass ? ns : NamespaceUtils.convertNamespaceToClass(ns);
    }

    DataType type(String t) throws Exception {
        t = t.trim();
        if (t.endsWith("]")) {
            int b = t.lastIndexOf('[');
            DataType e = type(t.substring(0, b));
            int n = Integer.parseInt(t.substring(b + 1, t.length() - 1));
            return new ArrayDataType(e, n, e.getLength());
        }
        if (t.endsWith("*")) {
            String base = t.substring(0, t.length() - 1).trim();
            return new PointerDataType(base.equals("void") ? VoidDataType.dataType : type(base));
        }
        switch (t) {
            case "uint": return UnsignedIntegerDataType.dataType;
            case "int": return IntegerDataType.dataType;
            case "ushort": return UnsignedShortDataType.dataType;
            case "uchar": return UnsignedCharDataType.dataType;
            case "char": return CharDataType.dataType;
            case "float": return FloatDataType.dataType;
            case "bool": return BooleanDataType.dataType;
            case "void": return VoidDataType.dataType;
            case "undefined1": return Undefined1DataType.dataType;
        }
        if (mt.containsKey(t)) return mt.get(t);
        // MT class struct (as associated with the class namespace by ApplyStructs)
        for (Namespace ns : NamespaceUtils.getNamespaceByPath(currentProgram, null, t)) {
            if (ns instanceof GhidraClass) {
                Structure s = VariableUtilities.findExistingClassStruct((GhidraClass) ns, dtm);
                if (s != null) return s;
            }
        }
        throw new Exception("unknown type " + t);
    }

    void applySig(Function f, String sig) throws Exception {
        // "<ret> <cc>(<type name>, ...)"; for __thiscall the explicit `this` is dropped (Ghidra adds it)
        int lp = sig.indexOf('('), sp = sig.lastIndexOf(' ', lp);
        String ret = sig.substring(0, sp).trim(), cc = sig.substring(sp + 1, lp).trim();
        String args = sig.substring(lp + 1, sig.length() - 1).trim();
        FunctionDefinitionDataType fd = new FunctionDefinitionDataType(f.getName(), dtm);
        fd.setReturnType(type(ret));
        List<ParameterDefinition> ps = new ArrayList<>();
        if (!args.isEmpty() && !args.equals("void")) {
            for (String p : args.split(",")) {
                p = p.trim();
                int k = p.lastIndexOf(' ');
                String tn = p.substring(0, k).trim(), nm = p.substring(k + 1).trim();
                if (cc.equals("__thiscall") && nm.equals("this")) continue;
                ps.add(new ParameterDefinitionImpl(nm, type(tn), ""));
            }
        }
        fd.setArguments(ps.toArray(new ParameterDefinition[0]));
        fd.setCallingConvention(cc);
        new ApplyFunctionSignatureCmd(f.getEntryPoint(), fd, SourceType.USER_DEFINED).applyTo(currentProgram, monitor);
    }

    void makeCoreTypes() {
        DataType u = UnsignedIntegerDataType.dataType, us = UnsignedShortDataType.dataType, vp = new PointerDataType(VoidDataType.dataType);
        DataType cp = new PointerDataType(CharDataType.dataType);
        StructureDataType dti = new StructureDataType(MT, "MtDTI", 0, dtm);
        Structure dtiR = (Structure) dtm.resolve(dti, DataTypeConflictHandler.REPLACE_HANDLER);
        DataType dtiP = new PointerDataType(dtiR);
        dtiR.add(new PointerDataType(vp), "vftable", "per-class MyDTI vtable: [0] dtor, [1] newInstance");
        dtiR.add(cp, "name", "");
        dtiR.add(dtiP, "next", "next sibling");
        dtiR.add(dtiP, "child", "first child");
        dtiR.add(dtiP, "parent", "");
        dtiR.add(dtiP, "hashNext", "chain in g_MtDTI_hash");
        dtiR.add(u, "sizeAndFlags", "object size in low 24 bits, flag byte (+0x1b): 1 abstract");
        dtiR.add(u, "id", "type id: crc32(name) & 0x7fffffff, or explicit");
        dtiR.setDescription("MT Framework type descriptor (LPC job 01/02)");
        mt.put("MtDTI", dtiR);

        StructureDataType pr = new StructureDataType(MT, "MtProperty", 0, dtm);
        Structure prR = (Structure) dtm.resolve(pr, DataTypeConflictHandler.REPLACE_HANDLER);
        DataType prP = new PointerDataType(prR);
        prR.add(cp, "name", "");
        prR.add(us, "type", "MT property type enum (3 bool, 6 u32, 12 f32, 20 vector3, 0x19 group, 0x80 resource ...)");
        prR.add(us, "attr", "0x80: accessor (getter/setter) instead of a direct address");
        prR.add(vp, "owner", "object the property belongs to");
        prR.add(vp, "addrOrGetter", "field address (this+offset), or getter when attr & 0x80");
        prR.add(u, "countOrArg", "array count for direct fields");
        prR.add(vp, "setter", "");
        prR.add(u, "extra18", "");
        prR.add(u, "extra1c", "");
        prR.add(prP, "next", "list link (set by MtPropertyList::add)");
        prR.add(prP, "prev", "");
        prR.setDescription("MT property descriptor, 0x28 bytes (LPC job 02)");
        mt.put("MtProperty", prR);

        StructureDataType pl = new StructureDataType(MT, "MtPropertyList", 0, dtm);
        pl.add(vp, "field0", "");
        pl.add(prP, "tail", "last added property");
        mt.put("MtPropertyList", dtm.resolve(pl, DataTypeConflictHandler.REPLACE_HANDLER));

        DataType ub = UnsignedCharDataType.dataType;
        StructureDataType ae = new StructureDataType(new CategoryPath("/LP2"), "AreaEntry", 0, dtm);
        ae.add(ub, "flags", "0x80 part start, 0x40 prologue (inferred), 0x20 epilogue, low 4 bits position in part");
        ae.add(ub, "episode", "0 tutorial, 1-6 campaign, 7 online, 8 bloody, 9 OP, 10 EN, 11 ST, 14 BE, 0xFF default");
        ae.add(ub, "part", "part (chapter group) within the episode");
        ae.add(ub, "chapter", "chapter number as in aArea_<ep>_<ch>; 0 prologue, 99 epilogue");
        ae.add(new ArrayDataType(ub, 4, 1), "link", "inferred: part, has-previous, next position (0xFF last), flag");
        ae.add(new ArrayDataType(ub, 4, 1), "info", "unknown; byte 3 = 1 on cutscene-only areas");
        ae.add(new PointerDataType(CharDataType.dataType), "areaName", "aArea_* class name, resolved with MtDTI::findByName");
        mt.put("AreaEntry", dtm.resolve(ae, DataTypeConflictHandler.REPLACE_HANDLER));

        StructureDataType al = new StructureDataType(MT, "MtAllocator", 0, dtm);
        al.add(new PointerDataType(vp), "vftable", "slot 5 (+0x14): void* alloc(uint size, uint align)");
        mt.put("MtAllocator", dtm.resolve(al, DataTypeConflictHandler.REPLACE_HANDLER));
    }
}
