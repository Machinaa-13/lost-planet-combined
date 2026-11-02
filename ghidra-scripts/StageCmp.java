// Quill: functions that read the current stage word (LP1 0x00CD3C50) and compare against LP1 stage codes.
// Args: <out.txt>. Output: addresses + our summary only (no decompiled code). Result: work/structure/lp1/stage_special_code.csv.
// @category LPC
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import ghidra.program.model.scalar.Scalar;
import java.io.*;
import java.util.*;
public class StageCmp extends GhidraScript {
  public void run() throws Exception {
    String[] a = getScriptArgs();
    Set<Long> stages = new HashSet<>();
    for (String s : "102 104 105 106 111 112 113 121 123 124 131 132 141 151 201 202 204 205 211 221 222 223 224 401 402 411 412 413 501 502 601 602 603 611 612 621 622".split(" ")) stages.add(Long.parseLong(s,16));
    Address g = toAddr(0x00cd3c50L);
    Set<Function> fs = new LinkedHashSet<>();
    for (Reference r : getReferencesTo(g)) { Function f = getFunctionContaining(r.getFromAddress()); if (f != null) fs.add(f); }
    try (PrintWriter w = new PrintWriter(new FileWriter(a[0]))) {
      w.println("readers=" + fs.size());
      for (Function f : fs) {
        TreeSet<String> hit = new TreeSet<>();
        for (Instruction ins : currentProgram.getListing().getInstructions(f.getBody(), true)) {
          String m = ins.getMnemonicString();
          if (!m.equals("CMP") && !m.equals("SUB") && !m.equals("ADD") ) continue;
          for (int op = 0; op < ins.getNumOperands(); op++) for (Object o : ins.getOpObjects(op))
            if (o instanceof Scalar) { long v = ((Scalar)o).getUnsignedValue(); if (stages.contains(v)) hit.add(Long.toHexString(v)); }
        }
        if (!hit.isEmpty()) w.println(f.getEntryPoint() + " " + f.getName() + " size=" + f.getBody().getNumAddresses() + " stages=" + hit);
      }
    }
  }
}
