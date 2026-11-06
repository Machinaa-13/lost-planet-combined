// Read-only export of everything a person or our scripts named in a program: non-default function names,
// non-default labels (renamed data/globals), comments (plate/pre/post/eol/repeatable) and user data types
// (structs/unions/enums/typedefs with their fields). Used by work\ghidra-sync\harvest.py to diff a teammate's
// Ghidra copy against the main project. Never modifies the program (run with -readOnly -noanalysis).
// Output: one tab-separated file, rows:
//   F <addr> <namespace> <name> <source>             function
//   L <addr> <namespace> <name> <source> <primary>   label (non-function symbol)
//   C <addr> <type> <text>                           comment (\n \t \\ escaped)
//   T <path> <kind> <size> <fieldsig>                data type; fieldsig = off:name:type;... (struct/union), name=val;... (enum), base (typedef)
// Args: <out.tsv>
// @category LPC
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.data.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.util.*;

public class ExportUserNames extends GhidraScript {
    static String esc(String s) {
        if (s == null) return "";
        return s.replace("\\", "\\\\").replace("\t", "\\t").replace("\r", "").replace("\n", "\\n");
    }

    @Override
    public void run() throws Exception {
        String out = getScriptArgs()[0];
        int nf = 0, nl = 0, nc = 0, nt = 0;
        try (PrintWriter w = new PrintWriter(new BufferedWriter(new OutputStreamWriter(new FileOutputStream(out), StandardCharsets.UTF_8)))) {
            w.println("#program\t" + currentProgram.getName());
            SymbolTable st = currentProgram.getSymbolTable();
            for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
                Symbol s = f.getSymbol();
                if (s.getSource() == SourceType.DEFAULT) continue;
                Namespace ns = f.getParentNamespace();
                String nsn = (ns == null || ns.isGlobal()) ? "" : ns.getName(true);
                w.println("F\t" + f.getEntryPoint() + "\t" + esc(nsn) + "\t" + esc(f.getName()) + "\t" + s.getSource());
                nf++;
            }
            SymbolIterator it = st.getAllSymbols(false);
            while (it.hasNext()) {
                Symbol s = it.next();
                if (s.getSymbolType() != SymbolType.LABEL) continue;
                if (s.getSource() == SourceType.DEFAULT) continue;
                if (!s.getAddress().isMemoryAddress()) continue;
                Namespace ns = s.getParentNamespace();
                String nsn = (ns == null || ns.isGlobal()) ? "" : ns.getName(true);
                w.println("L\t" + s.getAddress() + "\t" + esc(nsn) + "\t" + esc(s.getName()) + "\t" + s.getSource() + "\t" + (s.isPrimary() ? 1 : 0));
                nl++;
                if ((nl & 0xFFFF) == 0) monitor.checkCancelled();
            }
            Listing li = currentProgram.getListing();
            CommentType[] types = { CommentType.PLATE, CommentType.PRE, CommentType.POST, CommentType.EOL, CommentType.REPEATABLE };
            String[] tn = { "plate", "pre", "post", "eol", "repeatable" };
            for (int t = 0; t < types.length; t++) {
                AddressIterator ai = li.getCommentAddressIterator(types[t], currentProgram.getMemory(), true);
                while (ai.hasNext()) {
                    Address a = ai.next();
                    String c = li.getComment(types[t], a);
                    if (c == null) continue;
                    w.println("C\t" + a + "\t" + tn[t] + "\t" + esc(c));
                    nc++;
                }
            }
            DataTypeManager dtm = currentProgram.getDataTypeManager();
            Iterator<DataType> dit = dtm.getAllDataTypes();
            while (dit.hasNext()) {
                DataType dt = dit.next();
                if (dt instanceof BuiltInDataType || dt instanceof Pointer || dt instanceof Array) continue;
                if (dt.getSourceArchive() != null && dt.getSourceArchive().getArchiveType() == ArchiveType.BUILT_IN) continue;
                String kind; StringBuilder sig = new StringBuilder();
                if (dt instanceof Structure || dt instanceof Union) {
                    kind = dt instanceof Structure ? "struct" : "union";
                    for (DataTypeComponent c : ((Composite) dt).getDefinedComponents()) {
                        sig.append(Integer.toHexString(c.getOffset())).append(':').append(c.getFieldName() == null ? "" : c.getFieldName())
                           .append(':').append(c.getDataType().getName()).append(';');
                    }
                } else if (dt instanceof ghidra.program.model.data.Enum) {
                    kind = "enum";
                    ghidra.program.model.data.Enum e = (ghidra.program.model.data.Enum) dt;
                    for (String n : e.getNames()) sig.append(n).append('=').append(e.getValue(n)).append(';');
                } else if (dt instanceof TypeDef) {
                    kind = "typedef";
                    sig.append(((TypeDef) dt).getDataType().getPathName());
                } else if (dt instanceof FunctionDefinition) {
                    kind = "funcdef";
                    sig.append(((FunctionDefinition) dt).getPrototypeString());
                } else continue;
                w.println("T\t" + esc(dt.getPathName()) + "\t" + kind + "\t" + dt.getLength() + "\t" + esc(sig.toString()));
                nt++;
            }
        }
        println("LPC_EXPORT functions=" + nf + " labels=" + nl + " comments=" + nc + " types=" + nt);
    }
}
