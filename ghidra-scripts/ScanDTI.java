// Recovers MT Framework type descriptors (MtDTI) and the class vtables they belong to.
//
// Pattern (see notes/mt-dti.md):
//   push flag; push crc(0=compute); push size; push parentDTI; push "name"
//   mov ecx, <static DTI>; call MtDTI::MtDTI
//   push <atexit thunk>; mov [<static DTI>], <per-class DTI vtable>; call atexit
// Per-class DTI vtable: [0] dtor, [1] newInstance.
// Class vtables hold getDTI() = "mov eax, <static DTI>; ret".
//
// Args: <dti.csv> <dti_vtables.csv> [dtiCtorAddr]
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
import java.util.*;

public class ScanDTI extends GhidraScript {
    Memory mem;
    Listing listing;
    ReferenceManager rm;
    MemoryBlock text;

    static class Dti {
        long addr, parent, size, crc, dtiVt, newInst, ctor, init;
        int flag;
        String name;
        List<long[]> getdti = new ArrayList<>();  // {getdti addr}
        long vtable; int slot = -1; List<Long> entries = new ArrayList<>();
        String vtNote = "";
    }

    @Override
    public void run() throws Exception {
        String[] a = getScriptArgs();
        long ctorAddr = a.length > 2 ? Long.decode(a[2]) : 0x0078f840L;
        mem = currentProgram.getMemory();
        listing = currentProgram.getListing();
        rm = currentProgram.getReferenceManager();
        text = mem.getBlock(".text");

        Map<Long, Dti> dtis = new LinkedHashMap<>();
        for (Reference r : rm.getReferencesTo(toAddr(ctorAddr))) {
            if (!r.getReferenceType().isCall()) continue;
            Dti d = parseInit(r.getFromAddress());
            if (d != null) dtis.put(d.addr, d);
        }
        println("dti inits: " + dtis.size());

        // Map: dword value (pointing into .text) -> locations in non-exec blocks
        Map<Long, List<Long>> ptrs = new HashMap<>();
        for (MemoryBlock b : mem.getBlocks()) {
            if (b.isExecute() || !b.isInitialized()) continue;
            byte[] buf = new byte[(int) b.getSize()];
            b.getBytes(b.getStart(), buf);
            long base = b.getStart().getOffset();
            for (int i = 0; i + 4 <= buf.length; i += 4) {
                long v = (buf[i] & 0xffL) | (buf[i + 1] & 0xffL) << 8 | (buf[i + 2] & 0xffL) << 16 | (buf[i + 3] & 0xffL) << 24;
                if (inText(v)) ptrs.computeIfAbsent(v, k -> new ArrayList<>()).add(base + i);
            }
        }

        // getDTI functions
        Map<Integer, Integer> slotHist = new TreeMap<>();
        for (Dti d : dtis.values()) {
            for (Reference r : rm.getReferencesTo(toAddr(d.addr))) {
                Instruction ins = listing.getInstructionAt(r.getFromAddress());
                if (ins == null || !ins.getMnemonicString().equals("MOV")) continue;
                Register reg = ins.getRegister(0);
                if (reg == null || !reg.getName().equals("EAX")) continue;
                Instruction nx = ins.getNext();
                if (nx == null || !nx.getMnemonicString().equals("RET")) continue;
                d.getdti.add(new long[] { ins.getAddress().getOffset() });
            }
        }

        // Every table that holds any getDTI starts a vtable: use those starts as hard boundaries.
        Set<Long> allStarts = new HashSet<>();
        for (Dti d : dtis.values())
            for (long[] g : d.getdti)
                for (long loc : ptrs.getOrDefault(g[0], Collections.emptyList())) {
                    long st = vtStart(loc);
                    if (st > 0) allStarts.add(st);
                }

        // Find class vtable: the location holding a pointer to getDTI; the vtable start is the
        // nearest preceding slot that code references (the ctor's "mov [this], vtable").
        for (Dti d : dtis.values()) {
            List<Long> cands = new ArrayList<>();
            for (long[] g : d.getdti) {
                List<Long> locs = ptrs.get(g[0]);
                if (locs != null) cands.addAll(locs);
            }
            if (cands.isEmpty()) { d.vtNote = "no getDTI in any table"; continue; }
            // resolve each candidate location to a vtable start
            List<long[]> tables = new ArrayList<>();  // {start, loc}
            for (long loc : cands) {
                long st = vtStart(loc);
                if (st > 0) tables.add(new long[] { st, loc });
            }
            if (tables.isEmpty()) { d.vtNote = "no code-referenced start"; continue; }
            // getDTI belongs at slot 4. A table holding it elsewhere is another class's vtable with a
            // DTI-returning virtual (cArea family slot 9: aEpisodeBase returns &aGame::DTI there).
            List<long[]> slot4 = new ArrayList<>();
            for (long[] t : tables) if (t[1] - t[0] == 16) slot4.add(t);
            if (!slot4.isEmpty()) tables = slot4;
            long[] pick = null;
            // 1) the table the class ctor stores
            Set<Long> ctorStores = d.ctor != 0 ? storedImms(d.ctor) : Collections.emptySet();
            for (long[] t : tables) if (ctorStores.contains(t[0])) { pick = t; d.vtNote = "ctor-confirmed"; }
            // 2) else the table with the most code references: a base vtable is re-stored by every
            //    descendant's inlined ctor/dtor, an unregistered subclass's only by its own
            if (pick == null) {
                int best = -1;
                for (long[] t : tables) {
                    int n = codeRefCount(t[0]);
                    if (n > best) { best = n; pick = t; }
                }
                d.vtNote = tables.size() > 1 ? "most-refs-of-" + tables.size() : "unique";
            }
            if (tables.size() > 1) {
                StringBuilder sb = new StringBuilder();
                for (long[] t : tables) if (t != pick) sb.append(' ').append(hx(t[0]));
                d.vtNote += "; unregistered subclass vtables:" + sb;
            }
            long loc = pick[1];
            long start = pick[0];
            d.vtable = start;
            d.slot = (int) ((loc - start) / 4);
            slotHist.merge(d.slot, 1, Integer::sum);
            for (int i = 0; i < 2000; i++) {
                long s = start + 4L * i;
                if (i > 0 && (hasCodeRef(s) || allStarts.contains(s))) break;
                long v = dw(s);
                if (!inText(v)) break;
                d.entries.add(v);
            }
        }
        println("getDTI slot histogram: " + slotHist);

        Map<Long, String> names = new HashMap<>();
        for (Dti d : dtis.values()) names.put(d.addr, d.name);
        try (PrintWriter w = new PrintWriter(new OutputStreamWriter(new FileOutputStream(a[0]), StandardCharsets.UTF_8))) {
            w.println("dti,name,parent_dti,parent,size,flag,type_id,id_source,dti_vtable,new_instance,ctor,class_vtable,getdti,getdti_slot,vt_slots,init_site,note");
            for (Dti d : dtis.values()) {
                long crc = d.crc != 0 ? d.crc : (mtCrc(d.name) & 0x7fffffffL);
                String gd = d.getdti.isEmpty() ? "" : hx(d.getdti.get(0)[0]);
                w.println(String.join(",", hx(d.addr), d.name, hx(d.parent), names.getOrDefault(d.parent, d.parent == 0x018503b4L ? "MtObject" : "?"),
                    hx(d.size), Integer.toString(d.flag), hx(crc), d.crc == 0 ? "crc32(name)" : "explicit",
                    hx(d.dtiVt), hx(d.newInst), hx(d.ctor), d.vtable > 0 ? hx(d.vtable) : "", gd,
                    Integer.toString(d.slot), Integer.toString(d.entries.size()), hx(d.init), d.vtNote.replace(",", ";")));
            }
        }
        try (PrintWriter w = new PrintWriter(new OutputStreamWriter(new FileOutputStream(a[1]), StandardCharsets.UTF_8))) {
            w.println("class,vtable,slot,target");
            for (Dti d : dtis.values()) {
                for (int i = 0; i < d.entries.size(); i++) w.println(d.name + "," + hx(d.vtable) + "," + i + "," + hx(d.entries.get(i)));
            }
        }
        println("LPC_DONE dtis=" + dtis.size());
    }

    Dti parseInit(Address call) throws Exception {
        Dti d = new Dti();
        d.init = call.getOffset();
        List<Long> pushes = new ArrayList<>();
        Instruction ins = listing.getInstructionBefore(call);
        long ecx = -1;
        for (int i = 0; i < 14 && ins != null; i++) {
            String m = ins.getMnemonicString();
            if (m.equals("RET") || m.equals("CALL") || m.equals("JMP")) break;
            if (m.equals("MOV") && ins.getRegister(0) != null && ins.getRegister(0).getName().equals("ECX")) {
                Scalar s = ins.getScalar(1);
                if (s != null && ecx < 0) ecx = s.getUnsignedValue();
            }
            if (m.equals("PUSH")) {
                Scalar s = ins.getScalar(0);
                pushes.add(s == null ? -1L : s.getUnsignedValue());  // register push: unknown
            }
            if (pushes.size() == 5) break;
            ins = listing.getInstructionBefore(ins.getAddress());
        }
        if (ecx < 0 || pushes.size() < 4) return null;
        long nameP = pushes.get(0);
        d.name = cstr(nameP);
        if (d.name == null) return null;
        d.addr = ecx;
        d.parent = Math.max(0, pushes.get(1));
        d.size = Math.max(0, pushes.get(2));
        d.crc = pushes.size() > 3 ? Math.max(0, pushes.get(3)) : 0;
        d.flag = pushes.size() > 4 ? (int) Math.max(0, pushes.get(4)) : 0;
        if (d.parent == 0) d.parent = 0x018503b4L;
        // after the call: mov [dti], dtiVtable
        Instruction nx = listing.getInstructionAfter(call);
        for (int i = 0; i < 6 && nx != null; i++) {
            if (nx.getMnemonicString().equals("RET")) break;
            if (nx.getMnemonicString().equals("MOV")) {
                for (Reference r : nx.getReferencesFrom()) {
                    if (r.getReferenceType().isWrite() && r.getToAddress().getOffset() == d.addr) {
                        Scalar s = nx.getScalar(1);
                        if (s != null) d.dtiVt = s.getUnsignedValue();
                    }
                }
            }
            nx = nx.getNext();
        }
        if (d.dtiVt != 0) {
            d.newInst = dw(d.dtiVt + 4);
            d.ctor = findCtor(d.newInst);
        }
        return d;
    }

    // newInstance: alloc(size, align); test eax; jz; mov ecx, eax; (call|jmp) ctor
    long findCtor(long ni) {
        if (!inText(ni)) return 0;
        Instruction ins = listing.getInstructionAt(toAddr(ni));
        boolean ecxIsThis = false;
        for (int i = 0; i < 30 && ins != null; i++) {
            String m = ins.getMnemonicString();
            if (m.equals("MOV") && ins.getRegister(0) != null && ins.getRegister(0).getName().equals("ECX")
                && ins.getRegister(1) != null && ins.getRegister(1).getName().equals("EAX")) ecxIsThis = true;
            if (ecxIsThis && (m.equals("CALL") || m.equals("JMP"))) {
                for (Reference r : ins.getReferencesFrom()) {
                    if (r.getReferenceType().isFlow()) return r.getToAddress().getOffset();
                }
            }
            if (m.equals("RET") && ecxIsThis) break;
            ins = ins.getNext();
        }
        return 0;
    }

    // vtable start for a slot holding getDTI: slot 4 is the MtObject layout; otherwise walk back
    // to the nearest code-referenced slot.
    long vtStart(long loc) {
        long s4 = loc - 16;
        if (inText(dw(s4)) && inText(dw(s4 + 4)) && inText(dw(s4 + 8)) && inText(dw(s4 + 12)) && hasCodeRef(s4)) return s4;
        for (int k = 0; k <= 16; k++) {
            long s = loc - 4L * k;
            if (!inText(dw(s))) break;
            if (hasCodeRef(s)) return s;
        }
        return -1;
    }

    // immediates stored to memory in the first ~60 instructions of a function (vtable writes in a ctor)
    Set<Long> storedImms(long fn) {
        Set<Long> out = new HashSet<>();
        Instruction ins = listing.getInstructionAt(toAddr(fn));
        for (int i = 0; i < 60 && ins != null; i++) {
            if (ins.getMnemonicString().equals("MOV") && ins.getNumOperands() == 2) {
                Scalar s = ins.getScalar(1);
                if (s != null && ins.getRegister(0) == null) out.add(s.getUnsignedValue());
            }
            if (ins.getMnemonicString().equals("RET")) break;
            ins = ins.getNext();
        }
        return out;
    }

    int codeRefCount(long a) {
        int n = 0;
        for (Reference r : rm.getReferencesTo(toAddr(a))) if (listing.getInstructionAt(r.getFromAddress()) != null) n++;
        return n;
    }

    boolean hasCodeRef(long a) {
        for (Reference r : rm.getReferencesTo(toAddr(a))) {
            if (listing.getInstructionAt(r.getFromAddress()) != null) return true;
        }
        return false;
    }

    boolean inText(long v) { return v >= text.getStart().getOffset() && v <= text.getEnd().getOffset(); }

    long dw(long a) {
        try { return mem.getInt(toAddr(a)) & 0xffffffffL; } catch (Exception e) { return 0; }
    }

    String cstr(long a) {
        try {
            StringBuilder sb = new StringBuilder();
            for (int i = 0; i < 128; i++) {
                byte c = mem.getByte(toAddr(a + i));
                if (c == 0) break;
                if (c < 0x20 || c > 0x7e) return null;
                sb.append((char) c);
            }
            return sb.length() > 0 ? sb.toString() : null;
        } catch (Exception e) { return null; }
    }

    // MT's string hash (0x00791410): table-driven CRC-32, standard table at 0x016c2318,
    // init 0xffffffff passed by the caller, no final xor; the DTI keeps the low 31 bits.
    static long mtCrc(String s) {
        long c = 0xffffffffL;
        for (byte b : s.getBytes(StandardCharsets.US_ASCII)) {
            c ^= (b & 0xff);
            for (int k = 0; k < 8; k++) c = (c & 1) != 0 ? (c >>> 1) ^ 0xEDB88320L : c >>> 1;
        }
        return c;
    }

    static String hx(long v) { return v == 0 ? "" : String.format("0x%08x", v); }
}
