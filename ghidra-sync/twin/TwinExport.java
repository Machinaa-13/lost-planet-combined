// Twin: read-only export of per-function features for LP1 <-> LP2 matching (work\ghidra-sync\twin\README.md).
// Never modifies the program (run with -readOnly -noanalysis).
// One tab-separated row per function:
//   addr name namespace source size ninstr thunk_target bytes_md5 mnem_md5 callees strings globals consts mnems
//   callees  = call targets in instruction order (comma list, repeats kept)
//   strings  = string values referenced directly or through one pointer (\x1f separated, \t \n \\ escaped)
//   globals  = non-string data addresses referenced (comma list, unique, in order)
//   consts   = scalar operands >= 0x1000 that are not addresses in the program (comma list, unique, hex)
//   mnems    = instruction mnemonics, space separated
// Args: <out.tsv>
// @category LPC
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.mem.*;
import ghidra.program.model.scalar.Scalar;
import ghidra.program.model.symbol.*;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.*;

public class TwinExport extends GhidraScript {
    static String esc(String s) {
        if (s == null) return "";
        return s.replace("\\", "\\\\").replace("\t", "\\t").replace("\r", "\\r").replace("\n", "\\n").replace("\u001f", " ");
    }
    static String hex(byte[] d) {
        StringBuilder sb = new StringBuilder();
        for (byte b : d) sb.append(String.format("%02x", b & 0xff));
        return sb.toString();
    }

    String stringAt(Address a) {
        Data d = getDataAt(a);
        if (d == null) return null;
        if (d.hasStringValue()) {
            Object v = d.getValue();
            return v == null ? null : v.toString();
        }
        if (d.isPointer()) {
            Object v = d.getValue();
            if (v instanceof Address) {
                Data d2 = getDataAt((Address) v);
                if (d2 != null && d2.hasStringValue()) {
                    Object v2 = d2.getValue();
                    return v2 == null ? null : v2.toString();
                }
            }
        }
        return null;
    }

    @Override
    public void run() throws Exception {
        String out = getScriptArgs()[0];
        Listing listing = currentProgram.getListing();
        Memory mem = currentProgram.getMemory();
        FunctionManager fm = currentProgram.getFunctionManager();
        ReferenceManager rm = currentProgram.getReferenceManager();
        int n = 0;
        try (Writer w = new BufferedWriter(new OutputStreamWriter(new FileOutputStream(out), StandardCharsets.UTF_8))) {
            w.write("addr\tname\tnamespace\tsource\tsize\tninstr\tthunk_target\tbytes_md5\tmnem_md5\tcallees\tstrings\tglobals\tconsts\tmnems\n");
            FunctionIterator it = fm.getFunctions(true);
            while (it.hasNext()) {
                if (monitor.isCancelled()) break;
                Function f = it.next();
                if (f.isExternal()) continue;
                AddressSetView body = f.getBody();
                MessageDigest bmd = MessageDigest.getInstance("MD5");
                MessageDigest mmd = MessageDigest.getInstance("MD5");
                StringBuilder mn = new StringBuilder();
                List<String> callees = new ArrayList<>();
                LinkedHashSet<String> strs = new LinkedHashSet<>();
                LinkedHashSet<String> globs = new LinkedHashSet<>();
                LinkedHashSet<String> consts = new LinkedHashSet<>();
                int ni = 0;
                InstructionIterator ii = listing.getInstructions(body, true);
                while (ii.hasNext()) {
                    Instruction ins = ii.next();
                    ni++;
                    String m = ins.getMnemonicString();
                    if (mn.length() > 0) mn.append(' ');
                    mn.append(m);
                    mmd.update(m.getBytes(StandardCharsets.UTF_8));
                    mmd.update((byte) ' ');
                    try { bmd.update(ins.getBytes()); } catch (Exception e) { }
                    for (Reference r : ins.getReferencesFrom()) {
                        Address to = r.getToAddress();
                        RefType t = r.getReferenceType();
                        if (t.isCall()) {
                            callees.add(to.isExternalAddress() ? "EXT" : "0x" + to.toString());
                        } else if (t.isData() && to.isMemoryAddress()) {
                            String s = stringAt(to);
                            if (s != null) strs.add(esc(s));
                            else globs.add("0x" + to.toString());
                        }
                    }
                    for (int op = 0; op < ins.getNumOperands(); op++) {
                        for (Object o : ins.getOpObjects(op)) {
                            if (o instanceof Scalar) {
                                long v = ((Scalar) o).getUnsignedValue();
                                if (v >= 0x1000 && v != 0xffffffffL) {
                                    Address a = null;
                                    try { a = toAddr(v); } catch (Exception e) { }
                                    if (a == null || !mem.contains(a)) consts.add(Long.toHexString(v));
                                }
                            }
                        }
                    }
                }
                String thunk = "";
                if (f.isThunk()) {
                    Function tf = f.getThunkedFunction(false);
                    if (tf != null) thunk = tf.isExternal() ? "EXT:" + tf.getName() : "0x" + tf.getEntryPoint().toString();
                }
                Namespace ns = f.getParentNamespace();
                String nss = (ns == null || ns.isGlobal()) ? "" : ns.getName(true);
                w.write("0x" + f.getEntryPoint().toString() + "\t" + esc(f.getName()) + "\t" + esc(nss) + "\t" +
                        f.getSymbol().getSource().toString() + "\t" + body.getNumAddresses() + "\t" + ni + "\t" + thunk + "\t" +
                        hex(bmd.digest()) + "\t" + hex(mmd.digest()) + "\t" + String.join(",", callees) + "\t" +
                        String.join("\u001f", strs) + "\t" + String.join(",", globs) + "\t" + String.join(",", consts) + "\t" +
                        mn.toString() + "\n");
                n++;
            }
        }
        println("LPC_TWIN_EXPORT " + n + " functions -> " + out);
    }
}
