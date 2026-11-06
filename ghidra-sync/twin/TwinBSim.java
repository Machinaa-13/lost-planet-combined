// Twin: BSim signatures, local H2 database and nearest-neighbour queries, headless and resumable
// (work\ghidra-sync\twin\README.md). Never modifies the program (run with -readOnly -noanalysis).
// Modes (script args):
//   sigs   <chunkdir> [chunk=4000]  decompile all functions of currentProgram in chunks; per chunk write
//                                   sigs_NNN.xml (BSim DescriptionManager) and vec_NNN.tsv (addr, selfsig, hash:coef,...).
//                                   Existing chunks are skipped, so a stopped run resumes. Template medium_32.
//   insert <chunkdir> <dbfile>      create the H2 database <dbfile>(.mv.db) if missing (medium_32, no callgraph) and
//                                   insert every sigs_*.xml of <chunkdir> as one executable (skipped if already there).
//   query  <chunkdir> <dbfile> <outdir> [max=10] [thresh=0.5]
//                                   QueryNearest for every function in <chunkdir> against <dbfile>; per chunk writes
//                                   <outdir>/near_NNN.tsv: qaddr, qname, maddr, mname, similarity, significance.
// Stops cleanly between chunks when D:\Lost Planet Combined\work\STOP exists.
// @category LPC
import java.io.*;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.util.*;

import org.xml.sax.ErrorHandler;

import generic.lsh.vector.*;
import ghidra.app.script.GhidraScript;
import ghidra.features.bsim.query.*;
import ghidra.features.bsim.query.FunctionDatabase.BSimError;
import ghidra.features.bsim.query.client.Configuration;
import ghidra.features.bsim.query.description.*;
import ghidra.features.bsim.query.file.BSimH2FileDBConnectionManager;
import ghidra.features.bsim.query.file.BSimH2FileDBConnectionManager.BSimH2FileDataSource;
import ghidra.features.bsim.query.protocol.*;
import ghidra.framework.model.DomainFile;
import ghidra.framework.protocol.ghidra.GhidraURL;
import ghidra.program.model.listing.*;
import ghidra.util.xml.SpecXmlUtils;
import ghidra.xml.*;

public class TwinBSim extends GhidraScript {
    static final File STOP = new File("D:\\Lost Planet Combined\\work\\STOP");
    static final String TEMPLATE = "medium_32";

    LSHVectorFactory templateFactory() throws Exception {
        Configuration config = FunctionDatabase.loadConfigurationTemplate(TEMPLATE);
        LSHVectorFactory vf = FunctionDatabase.generateLSHVectorFactory();
        vf.set(config.weightfactory, config.idflookup, config.info.settings);
        return vf;
    }

    static List<File> chunks(File dir) {
        File[] fs = dir.listFiles((d, n) -> n.startsWith("sigs_") && n.endsWith(".xml"));
        List<File> l = new ArrayList<>(Arrays.asList(fs == null ? new File[0] : fs));
        Collections.sort(l);
        return l;
    }

    static DescriptionManager load(File f, LSHVectorFactory vf) throws Exception {
        ErrorHandler handler = SpecXmlUtils.getXmlHandler();
        XmlPullParser parser = XmlPullParserFactory.create(f, handler, false);
        DescriptionManager m = new DescriptionManager();
        m.restoreXml(parser, vf);
        parser.dispose();
        return m;
    }

    @Override
    public void run() throws Exception {
        String[] a = getScriptArgs();
        String mode = a[0];
        File dir = new File(a[1]);
        dir.mkdirs();
        if (mode.equals("sigs")) sigs(dir, a.length > 2 ? Integer.parseInt(a[2]) : 4000);
        else if (mode.equals("insert")) insert(dir, new File(a[2]));
        else if (mode.equals("query")) query(dir, new File(a[2]), new File(a[3]),
            a.length > 4 ? Integer.parseInt(a[4]) : 10, a.length > 5 ? Double.parseDouble(a[5]) : 0.5);
        else throw new IllegalArgumentException("mode " + mode);
    }

    void sigs(File dir, int chunk) throws Exception {
        LSHVectorFactory vf = templateFactory();
        List<Function> all = new ArrayList<>();
        for (Function f : currentProgram.getFunctionManager().getFunctionsNoStubs(true)) {
            if (!f.isExternal() && !f.isThunk()) all.add(f);
        }
        DomainFile dFile = currentProgram.getDomainFile();
        URL fileURL = dFile.getLocalProjectURL(null);
        String path = GhidraURL.getProjectPathname(fileURL);
        int lastSlash = path.lastIndexOf('/');
        path = lastSlash == 0 ? "/" : path.substring(0, lastSlash);
        String repo = GhidraURL.getProjectURL(fileURL).toExternalForm();
        int nchunks = (all.size() + chunk - 1) / chunk;
        println("LPC_TWIN sigs: " + all.size() + " functions, " + nchunks + " chunks");
        for (int c = 0; c < nchunks; c++) {
            File xf = new File(dir, String.format("sigs_%03d.xml", c));
            File vt = new File(dir, String.format("vec_%03d.tsv", c));
            if (xf.exists() && vt.exists()) continue;
            if (STOP.exists()) { println("LPC_TWIN STOP before chunk " + c); return; }
            List<Function> part = all.subList(c * chunk, Math.min(all.size(), (c + 1) * chunk));
            GenSignatures gensig = new GenSignatures(false);
            try {
                gensig.setVectorFactory(vf);
                gensig.openProgram(currentProgram, null, null, null, repo, path);
                gensig.scanFunctions(part.iterator(), part.size(), monitor);
                DescriptionManager man = gensig.getDescriptionManager();
                File tmpv = new File(vt.getPath() + ".tmp");
                try (Writer w = new BufferedWriter(new OutputStreamWriter(new FileOutputStream(tmpv), StandardCharsets.UTF_8))) {
                    Iterator<FunctionDescription> it = man.listAllFunctions();
                    while (it.hasNext()) {
                        FunctionDescription fd = it.next();
                        SignatureRecord sr = fd.getSignatureRecord();
                        if (sr == null) continue;
                        LSHVector v = sr.getLSHVector();
                        StringBuilder sb = new StringBuilder();
                        sb.append(String.format("0x%08x", fd.getAddress())).append('\t')
                          .append(String.format("%.3f", vf.getSelfSignificance(v))).append('\t');
                        HashEntry[] es = v.getEntries();
                        for (int i = 0; i < es.length; i++) {
                            if (i > 0) sb.append(',');
                            sb.append(Integer.toHexString(es[i].getHash())).append(':').append(String.format("%.5f", es[i].getCoeff()));
                        }
                        w.write(sb.append('\n').toString());
                    }
                }
                File tmpx = new File(xf.getPath() + ".tmp");
                try (Writer w = new BufferedWriter(new OutputStreamWriter(new FileOutputStream(tmpx), StandardCharsets.UTF_8))) {
                    man.saveXml(w);
                }
                tmpv.renameTo(vt);
                tmpx.renameTo(xf);
                println("LPC_TWIN chunk " + c + " done: " + man.numFunctions() + " sigs");
            } finally {
                gensig.dispose();
            }
        }
        println("LPC_TWIN sigs complete");
    }

    FunctionDatabase open(File db) throws Exception {
        BSimServerInfo info = new BSimServerInfo(db.getAbsolutePath());
        FunctionDatabase fdb = BSimClientFactory.buildClient(info, false);
        return fdb;
    }

    void disposeDS(File db) {
        BSimServerInfo info = new BSimServerInfo(db.getAbsolutePath());
        BSimH2FileDataSource bds = BSimH2FileDBConnectionManager.getDataSourceIfExists(info);
        if (bds != null) bds.dispose();
    }

    void insert(File dir, File db) throws Exception {
        File dbfile = new File(db.getAbsolutePath() + BSimServerInfo.H2_FILE_EXTENSION);
        try (FunctionDatabase fdb = open(db)) {
            if (!dbfile.exists()) {
                CreateDatabase cmd = new CreateDatabase();
                cmd.info = new DatabaseInformation();
                cmd.info.databasename = db.getName();
                cmd.config_template = TEMPLATE;
                cmd.info.trackcallgraph = false;
                if (cmd.execute(fdb) == null) throw new IOException(fdb.getLastError().message);
                println("LPC_TWIN created " + dbfile);
            }
        } finally { disposeDS(db); }
        try (FunctionDatabase fdb = open(db)) {
            if (!fdb.initialize()) throw new IOException(fdb.getLastError().message);
            LSHVectorFactory vf = fdb.getLSHVectorFactory();
            DescriptionManager all = new DescriptionManager();
            boolean first = true;
            for (File f : chunks(dir)) {
                DescriptionManager m = load(f, vf);
                if (first) { all.transferSettings(m); first = false; }
                Iterator<FunctionDescription> it = m.listAllFunctions();
                while (it.hasNext()) all.transferFunction(it.next(), true);
            }
            QueryExeInfo qe = new QueryExeInfo();
            for (ExecutableRecord er : all.getExecutableRecordSet()) qe.filterMd5 = er.getMd5();
            ResponseExe re = qe.execute(fdb);
            if (re != null && re.recordCount > 0) { println("LPC_TWIN already inserted"); return; }
            InsertRequest ins = new InsertRequest();
            ins.manage = all;
            if (ins.execute(fdb) == null) {
                BSimError e = fdb.getLastError();
                throw new IOException("insert failed: " + e.message);
            }
            println("LPC_TWIN inserted " + all.numFunctions() + " functions into " + dbfile);
        } finally { disposeDS(db); }
    }

    void query(File dir, File db, File outdir, int max, double thresh) throws Exception {
        outdir.mkdirs();
        try (FunctionDatabase fdb = open(db)) {
            if (!fdb.initialize()) throw new IOException(fdb.getLastError().message);
            LSHVectorFactory vf = fdb.getLSHVectorFactory();
            List<File> cs = chunks(dir);
            for (int c = 0; c < cs.size(); c++) {
                File out = new File(outdir, cs.get(c).getName().replace("sigs_", "near_").replace(".xml", ".tsv"));
                if (out.exists()) continue;
                if (STOP.exists()) { println("LPC_TWIN STOP before query chunk " + c); return; }
                DescriptionManager m = load(cs.get(c), vf);
                List<FunctionDescription> fds = new ArrayList<>();
                Iterator<FunctionDescription> it = m.listAllFunctions();
                while (it.hasNext()) fds.add(it.next());
                File tmp = new File(out.getPath() + ".tmp");
                int nres = 0;
                try (Writer w = new BufferedWriter(new OutputStreamWriter(new FileOutputStream(tmp), StandardCharsets.UTF_8))) {
                    for (int b = 0; b < fds.size(); b += 500) {
                        DescriptionManager sub = new DescriptionManager();
                        sub.transferSettings(m);
                        for (FunctionDescription fd : fds.subList(b, Math.min(fds.size(), b + 500)))
                            if (fd.getSignatureRecord() != null) sub.transferFunction(fd, true);
                        QueryNearest q = new QueryNearest();
                        q.manage = sub;
                        q.max = max;
                        q.thresh = thresh;
                        q.signifthresh = 0.0;
                        ResponseNearest r = q.execute(fdb);
                        if (r == null) throw new IOException("query failed: " + fdb.getLastError().message);
                        for (SimilarityResult sr : r.result) {
                            FunctionDescription base = sr.getBase();
                            Iterator<SimilarityNote> ni = sr.iterator();
                            while (ni.hasNext()) {
                                SimilarityNote n = ni.next();
                                FunctionDescription mf = n.getFunctionDescription();
                                w.write(String.format("0x%08x\t%s\t0x%08x\t%s\t%.4f\t%.3f\n", base.getAddress(),
                                    base.getFunctionName(), mf.getAddress(), mf.getFunctionName(), n.getSimilarity(),
                                    n.getSignificance()));
                                nres++;
                            }
                        }
                    }
                }
                tmp.renameTo(out);
                println("LPC_TWIN query chunk " + c + ": " + fds.size() + " functions, " + nres + " results");
            }
            println("LPC_TWIN query complete");
        } finally { disposeDS(db); }
    }
}
