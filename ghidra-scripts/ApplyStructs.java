// Builds MT class structs from structure/struct_plan.tsv (see py/build_structs.py) and types `this`.
//  - helper value types (MtVector3, MtMatrix, ...) under /MT
//  - each class namespace becomes a Ghidra class; its struct is the one Ghidra associates with the class
//    (VariableUtilities.findOrCreateClassStruct), so __thiscall methods get `this` typed automatically
//  - parent struct embedded at offset 0 (MtObject: vftable pointer), then the planned fields
//  - functions in each class namespace that we named are set to __thiscall
// WRITES TO THE PROJECT. Args: <struct_plan.tsv> <report.txt>
// @category LPC
import ghidra.app.script.GhidraScript;
import ghidra.app.util.NamespaceUtils;
import ghidra.program.model.data.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import ghidra.program.model.util.*;
import ghidra.program.model.pcode.*;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.util.*;

public class ApplyStructs extends GhidraScript {
    DataTypeManager dtm;
    CategoryPath MT = new CategoryPath("/MT");
    Map<String, DataType> helpers = new HashMap<>();
    Map<String, Structure> classStruct = new HashMap<>();
    Map<String, GhidraClass> classNs = new HashMap<>();

    @Override
    public void run() throws Exception {
        String[] a = getScriptArgs();
        dtm = currentProgram.getDataTypeManager();
        PrintWriter rep = new PrintWriter(new OutputStreamWriter(new FileOutputStream(a[1]), StandardCharsets.UTF_8));
        makeHelpers();

        List<String[]> cls = new ArrayList<>();
        Map<String, List<String[]>> fields = new LinkedHashMap<>();
        for (String line : Files.readAllLines(Paths.get(a[0]), StandardCharsets.UTF_8)) {
            String[] p = line.split("\t", -1);
            if (p[0].equals("C")) { cls.add(p); fields.put(p[1], new ArrayList<>()); }
            else if (p[0].equals("F")) fields.get(p[1]).add(p);
        }
        int made = 0, fieldsOk = 0, fieldsFail = 0, thisTyped = 0, parentFail = 0;
        // pass 1: namespaces -> classes, empty structs of the right size (so pointers like cResource * resolve)
        for (String[] c : cls) {
            String name = c[1];
            Namespace ns = NamespaceUtils.createNamespaceHierarchy(name, null, currentProgram, SourceType.USER_DEFINED);
            GhidraClass gc = ns instanceof GhidraClass ? (GhidraClass) ns : NamespaceUtils.convertNamespaceToClass(ns);
            classNs.put(name, gc);
            Structure s = VariableUtilities.findOrCreateClassStruct(gc, dtm);
            s = (Structure) dtm.resolve(s, DataTypeConflictHandler.KEEP_HANDLER);
            s.deleteAll();
            int size = Integer.parseInt(c[2]);
            s.setLength(size);  // an empty struct reports length 1, so grow-by-difference would be 1 short
            s.setDescription("MT class " + name + " (DTI size 0x" + Integer.toHexString(size) + "), from createProperty; LPC job 02");
            classStruct.put(name, s);
            made++;
        }
        // pass 2: parent + fields, parents first (plan is in topological order)
        for (String[] c : cls) {
            String name = c[1], parent = c[3];
            Structure s = classStruct.get(name);
            int size = Integer.parseInt(c[2]);
            if (!parent.equals("-") && classStruct.containsKey(parent)) {
                Structure ps = classStruct.get(parent);
                if (ps.getLength() <= size) {
                    try { s.replaceAtOffset(0, ps, ps.getLength(), "super_" + clean(parent), "base class " + parent); }
                    catch (Exception e) { parentFail++; }
                } else parentFail++;
            } else if (name.equals("MtObject") || parent.equals("-")) {
                s.replaceAtOffset(0, new PointerDataType(new PointerDataType(VoidDataType.dataType)), 4, "vftable", "");
            }
            for (String[] f : fields.get(name)) {
                int off = Integer.parseInt(f[2]);
                try {
                    DataType dt = resolve(f[4]);
                    int cnt = Integer.parseInt(f[5]);
                    if (cnt > 1) dt = new ArrayDataType(dt, cnt, dt.getLength());
                    s.replaceAtOffset(off, dt, dt.getLength(), f[3], f[6]);
                    fieldsOk++;
                } catch (Exception e) {
                    fieldsFail++;
                    if (fieldsFail < 15) rep.println("field fail " + name + "+" + off + " " + f[3] + " " + f[4] + ": " + e.getMessage());
                }
            }
        }
        // pass 3: __thiscall on the methods we named, so `this` becomes <Class> *
        for (Map.Entry<String, GhidraClass> e : classNs.entrySet()) {
            for (Symbol sym : currentProgram.getSymbolTable().getSymbols(e.getValue())) {
                if (sym.getSymbolType() != SymbolType.FUNCTION) continue;
                Function f = (Function) sym.getObject();
                if (f == null || f.isThunk()) continue;
                boolean ours = false;
                for (Bookmark b : currentProgram.getBookmarkManager().getBookmarks(f.getEntryPoint()))
                    if (b.getCategory().startsWith("LPC")) ours = true;
                if (!ours) continue;
                try {
                    if (!"__thiscall".equals(f.getCallingConventionName())) f.setCallingConvention("__thiscall");
                    thisTyped++;
                } catch (Exception x) { /* keep going */ }
            }
        }
        rep.println("structs=" + made + " fields_ok=" + fieldsOk + " fields_fail=" + fieldsFail + " parent_fail=" + parentFail + " thiscall_methods=" + thisTyped);
        rep.close();
        println("LPC_DONE structs=" + made + " fields=" + fieldsOk + " fail=" + fieldsFail + " thiscall=" + thisTyped);
    }

    static String clean(String s) { return s.replaceAll("[^A-Za-z0-9_]", "_"); }

    DataType resolve(String t) throws Exception {
        t = t.trim();
        if (t.endsWith("*")) {
            String base = t.substring(0, t.length() - 1).trim();
            DataType b = base.equals("void") ? VoidDataType.dataType : resolve(base);
            return new PointerDataType(b);
        }
        if (t.startsWith("undefined1[")) {
            int n = Integer.parseInt(t.substring(11, t.length() - 1));
            return new ArrayDataType(Undefined1DataType.dataType, n, 1);
        }
        switch (t) {
            case "bool": return BooleanDataType.dataType;
            case "uchar": return UnsignedCharDataType.dataType;
            case "ushort": return UnsignedShortDataType.dataType;
            case "uint": return UnsignedIntegerDataType.dataType;
            case "ulonglong": return UnsignedLongLongDataType.dataType;
            case "char": return SignedCharDataType.dataType;
            case "short": return ShortDataType.dataType;
            case "int": return IntegerDataType.dataType;
            case "longlong": return LongLongDataType.dataType;
            case "float": return FloatDataType.dataType;
            case "double": return DoubleDataType.dataType;
        }
        if (helpers.containsKey(t)) return helpers.get(t);
        if (classStruct.containsKey(t)) return classStruct.get(t);
        throw new Exception("unknown type " + t);
    }

    Structure st(String name, int len, Object... comps) {
        StructureDataType s = new StructureDataType(MT, name, 0, dtm);
        for (int i = 0; i < comps.length; i += 2) s.add((DataType) comps[i + 1], (String) comps[i], "");
        if (s.getLength() < len) s.growStructure(len - s.getLength());
        Structure r = (Structure) dtm.resolve(s, DataTypeConflictHandler.REPLACE_HANDLER);
        helpers.put(name, r);
        return r;
    }

    void makeHelpers() {
        DataType f = FloatDataType.dataType, i = IntegerDataType.dataType, u = UnsignedIntegerDataType.dataType;
        st("MtString", 0);
        st("MtColor", 4, "rgba", u);
        st("MtPoint", 8, "x", i, "y", i);
        st("MtSize", 8, "w", i, "h", i);
        st("MtRect", 16, "l", i, "t", i, "r", i, "b", i);
        st("MtVector2", 8, "x", f, "y", f);
        st("MtFloat2", 8, "x", f, "y", f);
        st("MtFloat3", 12, "x", f, "y", f, "z", f);
        st("MtFloat4", 16, "x", f, "y", f, "z", f, "w", f);
        Structure v3 = st("MtVector3", 16, "x", f, "y", f, "z", f, "pad", f);
        st("MtVector4", 16, "x", f, "y", f, "z", f, "w", f);
        st("MtQuaternion", 16, "x", f, "y", f, "z", f, "w", f);
        st("MtMatrix", 64, "m", new ArrayDataType(f, 16, 4));
        st("MtTime", 8, "value", UnsignedLongLongDataType.dataType);
        st("MtEaseCurve", 8, "p1", f, "p2", f);
        st("MtRangeF", 8, "min", f, "max", f);
        st("MtHermiteCurve", 64, "x", new ArrayDataType(f, 8, 4), "y", new ArrayDataType(f, 8, 4));
        st("MtSphere", 16, "pos", helpers.get("MtFloat3"), "r", f);
        st("MtAABB", 32, "minpos", v3, "maxpos", v3);
        st("MtLineSegment", 32, "p0", v3, "p1", v3);
        st("MtLineSegment4", 32, "p0", v3, "p1", v3);
        st("MtCapsule", 48, "p0", v3, "p1", v3, "r", f);
        st("MtCylinder", 48, "p0", v3, "p1", v3, "r", f);
        st("MtTriangle", 48, "p0", v3, "p1", v3, "p2", v3);
        st("MtOBB", 80, "coord", helpers.get("MtMatrix"), "extent", v3);
    }
}
