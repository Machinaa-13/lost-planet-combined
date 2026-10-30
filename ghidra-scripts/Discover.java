// Code discovery for vtable-only code that Ghidra's auto-analysis never reached.
// Seeds (repeated until nothing new, max 6 rounds):
//   - MtDTI static inits: per-class DTI vtable [0] dtor, [1] newInstance; getDTI stubs
//   - entries of pointer runs (>= 2 consecutive dwords into .text) in non-exec blocks that are
//     referenced by something, or that contain an already-known function entry
// Each seed is disassembled (following flow), made a function, then auto-analysis runs on changes.
// WRITES TO THE PROJECT. Args: <report.txt> [dtiCtorAddr]
// @category LPC
import ghidra.app.cmd.disassemble.DisassembleCommand;
import ghidra.app.cmd.function.CreateFunctionCmd;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.mem.*;
import ghidra.program.model.scalar.Scalar;
import ghidra.program.model.symbol.*;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.util.*;

public class Discover extends GhidraScript {
    Memory mem; Listing listing; ReferenceManager rm; FunctionManager fm; MemoryBlock text;
    PrintWriter rep;

    @Override
    public void run() throws Exception {
        String[] a = getScriptArgs();
        long ctorAddr = a.length > 1 ? Long.decode(a[1]) : 0x0078f840L;
        mem = currentProgram.getMemory(); listing = currentProgram.getListing();
        rm = currentProgram.getReferenceManager(); fm = currentProgram.getFunctionManager();
        text = mem.getBlock(".text");
        rep = new PrintWriter(new OutputStreamWriter(new FileOutputStream(a[0]), StandardCharsets.UTF_8));
        stats("before");
        for (int round = 1; round <= 6; round++) {
            Set<Long> seeds = new TreeSet<>();
            dtiSeeds(ctorAddr, seeds);
            int fromDti = seeds.size();
            tableSeeds(seeds);
            int created = 0, disasm = 0, skippedMid = 0, bad = 0;
            for (long s : seeds) {
                if (monitor.isCancelled()) break;
                Address ad = toAddr(s);
                if (fm.getFunctionAt(ad) != null) continue;
                Function inside = fm.getFunctionContaining(ad);
                if (inside != null) { skippedMid++; continue; }
                if (listing.getInstructionAt(ad) == null) {
                    if (listing.getInstructionContaining(ad) != null) { bad++; continue; }
                    if (listing.getDefinedDataContaining(ad) != null) { bad++; continue; }
                    if (!plausibleStart(ad)) { bad++; continue; }
                    DisassembleCommand dc = new DisassembleCommand(ad, null, true);
                    if (!dc.applyTo(currentProgram, monitor) || listing.getInstructionAt(ad) == null) { bad++; continue; }
                    disasm++;
                }
                CreateFunctionCmd cf = new CreateFunctionCmd(ad);
                if (cf.applyTo(currentProgram, monitor)) created++; else bad++;
            }
            rep.println("round " + round + ": seeds=" + seeds.size() + " (dti " + fromDti + ") disassembled=" + disasm
                + " functions_created=" + created + " skipped_mid_function=" + skippedMid + " rejected=" + bad);
            rep.flush();
            println("LPC_ROUND " + round + " created=" + created);
            analyzeChanges(currentProgram);
            if (created == 0) break;
        }
        stats("after");
        rep.close();
        println("LPC_DONE");
    }

    void stats(String tag) {
        long insBytes = 0;
        for (Instruction i : listing.getInstructions(text.getStart(), true)) {
            if (!text.contains(i.getAddress())) break;
            insBytes += i.getLength();
        }
        long fnBytes = 0; int n = 0;
        for (Function f : fm.getFunctions(true)) { n++; fnBytes += f.getBody().getNumAddresses(); }
        rep.println(tag + ": functions=" + n + " text_bytes=" + text.getSize() + " instruction_bytes=" + insBytes
            + String.format(" (%.1f%%)", 100.0 * insBytes / text.getSize()) + " function_body_bytes=" + fnBytes);
        rep.flush();
    }

    boolean plausibleStart(Address ad) {
        try {
            int b0 = mem.getByte(ad) & 0xff, b1 = mem.getByte(ad.add(1)) & 0xff;
            if (b0 == 0x00 && b1 == 0x00) return false;
            if (b0 == 0xcc || b0 == 0xff && b1 == 0xff) return false;
            return true;
        } catch (Exception e) { return false; }
    }

    boolean inText(long v) { return v >= text.getStart().getOffset() && v <= text.getEnd().getOffset(); }

    long dw(long a) { try { return mem.getInt(toAddr(a)) & 0xffffffffL; } catch (Exception e) { return 0; } }

    void dtiSeeds(long ctorAddr, Set<Long> seeds) {
        for (Reference r : rm.getReferencesTo(toAddr(ctorAddr))) {
            if (!r.getReferenceType().isCall()) continue;
            Instruction ins = listing.getInstructionBefore(r.getFromAddress());
            long dti = -1;
            for (int i = 0; i < 14 && ins != null; i++) {
                if (ins.getMnemonicString().equals("MOV") && ins.getRegister(0) != null && ins.getRegister(0).getName().equals("ECX")) {
                    Scalar s = ins.getScalar(1);
                    if (s != null) { dti = s.getUnsignedValue(); break; }
                }
                ins = listing.getInstructionBefore(ins.getAddress());
            }
            Instruction nx = listing.getInstructionAfter(r.getFromAddress());
            for (int i = 0; i < 6 && nx != null && dti > 0; i++) {
                if (nx.getMnemonicString().equals("MOV")) {
                    for (Reference w : nx.getReferencesFrom()) {
                        if (w.getReferenceType().isWrite() && w.getToAddress().getOffset() == dti) {
                            Scalar s = nx.getScalar(1);
                            if (s != null) {
                                long vt = s.getUnsignedValue();
                                for (int k = 0; k < 2; k++) if (inText(dw(vt + 4L * k))) seeds.add(dw(vt + 4L * k));
                            }
                        }
                    }
                }
                nx = nx.getNext();
            }
            if (dti > 0) {
                for (Reference g : rm.getReferencesTo(toAddr(dti))) {
                    Instruction gi = listing.getInstructionAt(g.getFromAddress());
                    if (gi != null && gi.getMnemonicString().equals("MOV") && gi.getRegister(0) != null
                        && gi.getRegister(0).getName().equals("EAX") && gi.getNext() != null
                        && gi.getNext().getMnemonicString().equals("RET")) seeds.add(gi.getAddress().getOffset());
                }
            }
        }
    }

    void tableSeeds(Set<Long> seeds) throws Exception {
        for (MemoryBlock b : mem.getBlocks()) {
            if (b.isExecute() || !b.isInitialized()) continue;
            byte[] buf = new byte[(int) b.getSize()];
            b.getBytes(b.getStart(), buf);
            long base = b.getStart().getOffset();
            int i = 0;
            while (i + 4 <= buf.length) {
                int j = i;
                List<Long> run = new ArrayList<>();
                while (j + 4 <= buf.length) {
                    long v = (buf[j] & 0xffL) | (buf[j + 1] & 0xffL) << 8 | (buf[j + 2] & 0xffL) << 16 | (buf[j + 3] & 0xffL) << 24;
                    if (!inText(v)) break;
                    run.add(v);
                    j += 4;
                }
                if (run.size() >= 2) {
                    boolean referenced = false, hasKnown = false;
                    for (int k = 0; k < run.size(); k++) {
                        if (rm.getReferenceCountTo(toAddr(base + i + 4L * k)) > 0) referenced = true;
                        if (fm.getFunctionAt(toAddr(run.get(k))) != null) hasKnown = true;
                    }
                    if (referenced || hasKnown) seeds.addAll(run);
                }
                i = run.isEmpty() ? i + 4 : j;
            }
        }
    }
}
