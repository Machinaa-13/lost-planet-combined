// Splits functions that Ghidra merged across a real function start: a vtable/function-table
// target that lies inside another function's body, right after a terminal instruction
// (RET / JMP / INT3 padding / NOP padding). Creates the new function and recomputes the host body.
// WRITES TO THE PROJECT. Args: <report.txt>
// @category LPC
import ghidra.app.cmd.function.CreateFunctionCmd;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.mem.*;
import ghidra.program.model.symbol.*;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.util.*;

public class SplitMerged extends GhidraScript {
    @Override
    public void run() throws Exception {
        Memory mem = currentProgram.getMemory();
        Listing listing = currentProgram.getListing();
        FunctionManager fm = currentProgram.getFunctionManager();
        ReferenceManager rm = currentProgram.getReferenceManager();
        MemoryBlock text = mem.getBlock(".text");
        long t0 = text.getStart().getOffset(), t1 = text.getEnd().getOffset();
        PrintWriter rep = new PrintWriter(new OutputStreamWriter(new FileOutputStream(getScriptArgs()[0]), StandardCharsets.UTF_8));

        // targets of pointer runs (>=2) in data blocks that something references or that hold known functions
        TreeSet<Long> seeds = new TreeSet<>();
        for (MemoryBlock b : mem.getBlocks()) {
            if (b.isExecute() || !b.isInitialized()) continue;
            byte[] buf = new byte[(int) b.getSize()];
            b.getBytes(b.getStart(), buf);
            long base = b.getStart().getOffset();
            int i = 0;
            while (i + 4 <= buf.length) {
                int j = i; List<Long> run = new ArrayList<>();
                while (j + 4 <= buf.length) {
                    long v = (buf[j] & 0xffL) | (buf[j + 1] & 0xffL) << 8 | (buf[j + 2] & 0xffL) << 16 | (buf[j + 3] & 0xffL) << 24;
                    if (v < t0 || v > t1) break;
                    run.add(v); j += 4;
                }
                if (run.size() >= 2) {
                    boolean ok = false;
                    for (int k = 0; k < run.size() && !ok; k++)
                        ok = rm.getReferenceCountTo(toAddr(base + i + 4L * k)) > 0 || fm.getFunctionAt(toAddr(run.get(k))) != null;
                    if (ok) seeds.addAll(run);
                }
                i = run.isEmpty() ? i + 4 : j;
            }
        }
        int split = 0, notTerminal = 0, failed = 0;
        Set<Function> hosts = new HashSet<>();
        for (long s : seeds) {
            Address ad = toAddr(s);
            if (fm.getFunctionAt(ad) != null) continue;
            Function host = fm.getFunctionContaining(ad);
            if (host == null || listing.getInstructionAt(ad) == null) continue;
            Instruction prev = listing.getInstructionBefore(ad);
            boolean terminal = false;
            if (prev != null) {
                String m = prev.getMnemonicString();
                terminal = m.equals("RET") || m.equals("JMP") || m.equals("INT3") || m.equals("NOP")
                    || prev.getFlowType().isTerminal() || (prev.getFlowType().isJump() && !prev.getFlowType().isConditional());
                // gap of padding bytes before ad also counts
                if (!terminal && prev.getMaxAddress().next() != null && !prev.getMaxAddress().next().equals(ad)) terminal = true;
            }
            if (!terminal) { notTerminal++; continue; }
            CreateFunctionCmd cf = new CreateFunctionCmd(null, ad, null, SourceType.DEFAULT, false, true);
            if (cf.applyTo(currentProgram, monitor) && fm.getFunctionAt(ad) != null) { split++; hosts.add(host); }
            else failed++;
        }
        int fixed = 0;
        for (Function h : hosts) {
            if (h.isDeleted()) continue;
            if (CreateFunctionCmd.fixupFunctionBody(currentProgram, h, monitor)) fixed++;
        }
        rep.println("split: created=" + split + " hosts_fixed=" + fixed + " not_after_terminal=" + notTerminal + " failed=" + failed
            + " functions_now=" + fm.getFunctionCount());
        rep.close();
        analyzeChanges(currentProgram);
        println("LPC_DONE split=" + split);
    }
}
