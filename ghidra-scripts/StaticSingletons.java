// Static complement to EmuSingletons: in each system's ctor (and the functions its newInstance calls),
// find "mov [global], reg" where reg holds `this` (ECX at entry, or a register copied from it), with
// global in .data/.bss. Read-only. Args: <dti.csv> <out.csv> [class regex]
// @category LPC
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.lang.Register;
import ghidra.program.model.listing.*;
import ghidra.program.model.mem.*;
import ghidra.program.model.scalar.Scalar;
import ghidra.program.model.symbol.*;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.util.*;

public class StaticSingletons extends GhidraScript {
    MemoryBlock data;

    @Override
    public void run() throws Exception {
        String[] a = getScriptArgs();
        String re = a.length > 2 ? a[2] : "^s[A-Za-z0-9_]+$";
        data = currentProgram.getMemory().getBlock(".data");
        List<String> lines = Files.readAllLines(Paths.get(a[0]));
        String[] h = lines.get(0).split(",");
        int iN = idx(h, "name"), iNi = idx(h, "new_instance"), iC = idx(h, "ctor");
        FunctionManager fm = currentProgram.getFunctionManager();
        try (PrintWriter w = new PrintWriter(new OutputStreamWriter(new FileOutputStream(a[1]), StandardCharsets.UTF_8))) {
            w.println("class,function,store_at,global");
            for (int i = 1; i < lines.size(); i++) {
                String[] c = lines.get(i).split(",", -1);
                if (!c[iN].matches(re)) continue;
                Set<Function> fs = new LinkedHashSet<>();
                if (!c[iC].isEmpty() && fm.getFunctionAt(toAddr(Long.decode(c[iC]))) != null) fs.add(fm.getFunctionAt(toAddr(Long.decode(c[iC]))));
                if (!c[iNi].isEmpty()) {
                    Function ni = fm.getFunctionAt(toAddr(Long.decode(c[iNi])));
                    if (ni != null) { fs.add(ni); fs.addAll(ni.getCalledFunctions(monitor)); }
                }
                // functions in the class namespace named like the class (ctor)
                for (Symbol s : currentProgram.getSymbolTable().getSymbols(c[iN].split("::")[c[iN].split("::").length - 1])) {
                    if (s.getSymbolType() == SymbolType.FUNCTION && s.getParentNamespace().getName(true).equals(c[iN])) fs.add((Function) s.getObject());
                }
                for (Function f : fs) scan(w, c[iN], f);
                // dtor clearing a global ("mov [g], 0"): weaker evidence, used when no ctor store is found
                for (Symbol s : currentProgram.getSymbolTable().getSymbols("dtor")) {
                    if (s.getSymbolType() != SymbolType.FUNCTION || !s.getParentNamespace().getName(true).equals(c[iN])) continue;
                    Function d = (Function) s.getObject();
                    for (Instruction ins : currentProgram.getListing().getInstructions(d.getBody(), true)) {
                        if (!ins.getMnemonicString().equals("MOV") || ins.getRegister(0) != null) continue;
                        Scalar v = ins.getScalar(1);
                        if (v == null || v.getValue() != 0) continue;
                        for (Reference r : ins.getReferencesFrom())
                            if (r.getReferenceType().isWrite() && data.contains(r.getToAddress()))
                                w.println(c[iN] + ",dtor-clear:" + d.getName(true) + "," + ins.getAddress() + ",0x" + r.getToAddress());
                    }
                }
            }
        }
        println("LPC_DONE");
    }

    static int idx(String[] h, String k) { for (int i = 0; i < h.length; i++) if (h[i].equals(k)) return i; return -1; }

    void scan(PrintWriter w, String cls, Function f) {
        Set<String> thisRegs = new HashSet<>(Collections.singleton("ECX"));
        for (Instruction ins : currentProgram.getListing().getInstructions(f.getBody(), true)) {
            String m = ins.getMnemonicString();
            if (m.equals("CALL")) thisRegs.remove("ECX");  // ECX is clobbered by calls
            if (!m.equals("MOV") || ins.getNumOperands() != 2) continue;
            Register dst = ins.getRegister(0), src = ins.getRegister(1);
            if (dst != null) {
                if (src != null && thisRegs.contains(src.getName())) thisRegs.add(dst.getName());
                else thisRegs.remove(dst.getName());
                continue;
            }
            if (src == null || !thisRegs.contains(src.getName())) continue;
            for (Reference r : ins.getReferencesFrom()) {
                Address to = r.getToAddress();
                if (r.getReferenceType().isWrite() && data.contains(to) && ins.getOpObjects(0).length == 1)
                    w.println(cls + "," + f.getName(true) + "," + ins.getAddress() + ",0x" + to);
            }
        }
    }
}
