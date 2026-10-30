// Smoke test: prints program info and function count.
// @category LPC
import ghidra.app.script.GhidraScript;

public class Smoke extends GhidraScript {
    @Override
    public void run() throws Exception {
        println("LPC_SMOKE program=" + currentProgram.getName()
            + " functions=" + currentProgram.getFunctionManager().getFunctionCount()
            + " image=" + currentProgram.getImageBase()
            + " lang=" + currentProgram.getLanguageID());
        for (var b : currentProgram.getMemory().getBlocks()) {
            println("LPC_BLOCK " + b.getName() + " " + b.getStart() + "-" + b.getEnd() + " x=" + b.isExecute());
        }
    }
}
