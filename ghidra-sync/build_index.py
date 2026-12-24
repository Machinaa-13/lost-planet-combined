"""Builds the code index of the shared Ghidra server offline and in parallel (Names1, 2026-12-23).

The server builds its index with one decompiler and one embedding call, on its first start (LP2: 24 min). This script
writes the same ChromaDB collection into a folder of its own, with several workers, from a project nobody else has
open (a copy, or the main project while the server is stopped). Nothing is ever saved into the project.

Run with the server's python:
  tools\\pyghidra-mcp\\venv\\Scripts\\python.exe work\\ghidra-sync\\build_index.py --gpr <LP2.gpr> --out <new folder> [--workers 8]
  ... --check 200      only compare 200 random functions, one decompiler against <workers> decompilers, build nothing
--plain embeds the C text alone, as the package does. Default: the words of the name, the note and the names of the
called functions go in front, because the small model reads only the first ~256 tokens. The stored text is the same.
To switch: stop the server, rename <proj>-pyghidra-mcp\\chromadb, move <out> to that name, start the server.
"""
import argparse
import concurrent.futures as cf
import ctypes
import os
import random
import re
import sys
import threading
import time
from pathlib import Path

ROOT = Path(r"D:\Lost Planet Combined")
CALL = re.compile(r"\b((?:\w+::)+~?\w+|\w{4,})\s*\(")


def words(s):
    return re.sub(r"(?<=[a-z0-9])(?=[A-Z])|::|_", " ", s)


def embed_text(name, note, code):
    seen = []
    for m in CALL.findall(code):
        if not m.startswith(("FUN_", "LAB_", "CONCAT", "SUB")) and m != name and m not in seen:
            seen.append(m)
    own = "" if name.startswith("FUN_") else words(name)
    return "%s. %s\ncalls: %s\n%s" % (own, note, ", ".join(words(m) for m in seen[:12]), code)


def embedder():
    """Same model, cut and pooling as chromadb's ONNXMiniLM_L6_V2, one thread per call, padding only as far as needed."""
    import numpy as np
    import onnxruntime as ort
    from chromadb.utils.embedding_functions.onnx_mini_lm_l6_v2 import ONNXMiniLM_L6_V2
    base = ONNXMiniLM_L6_V2(preferred_providers=["CPUExecutionProvider"])
    base._download_model_if_not_exists()
    so = ort.SessionOptions()
    so.log_severity_level = 3
    so.intra_op_num_threads = 1
    model = ort.InferenceSession(os.path.join(base.DOWNLOAD_PATH, base.EXTRACTED_FOLDER_NAME, "model.onnx"),
                                 providers=["CPUExecutionProvider"], sess_options=so)
    tok = base.tokenizer
    tok.enable_padding(pad_id=0, pad_token="[PAD]")

    def run(texts):
        enc = tok.encode_batch(texts)
        ids = np.array([e.ids for e in enc], dtype=np.int64)
        mask = np.array([e.attention_mask for e in enc], dtype=np.int64)
        h = model.run(None, {"input_ids": ids, "attention_mask": mask, "token_type_ids": np.zeros_like(ids)})[0]
        m = mask[:, :, None].astype(np.float32)
        v = (h * m).sum(1) / np.clip(m.sum(1), 1e-9, None)
        return (v / np.clip(np.linalg.norm(v, axis=1, keepdims=True), 1e-12, None)).astype(np.float32)
    return run


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--gpr", required=True)
    ap.add_argument("--out", help="folder for the new chromadb (must not exist)")
    ap.add_argument("--workers", type=int, default=8)
    ap.add_argument("--check", type=int, default=0)
    ap.add_argument("--plain", action="store_true")
    ap.add_argument("--heap", default="6g")
    a = ap.parse_args()
    if not a.check and (not a.out or Path(a.out).exists()):
        sys.exit("--out must name a folder that does not exist yet")
    if (ROOT / "work" / "STOP").exists():
        sys.exit("work\\STOP exists")
    ctypes.windll.kernel32.SetPriorityClass(ctypes.c_void_p(-1), 0x4000)  # below normal; child processes get it too
    os.environ.setdefault("GHIDRA_INSTALL_DIR", str(ROOT / "tools" / "ghidra_12.2_PUBLIC"))
    os.environ["JAVA_TOOL_OPTIONS"] = "-Xmx" + a.heap
    os.environ["ANONYMIZED_TELEMETRY"] = "False"

    import pyghidra
    pyghidra.start()
    from ghidra.app.decompiler import DecompInterface, DecompileOptions
    from ghidra.util.task import ConsoleTaskMonitor
    from java.lang import Object

    gpr = Path(a.gpr).resolve()
    t0 = time.time()
    project = pyghidra.open_project(str(gpr.parent), gpr.stem)
    me = Object()
    f = project.getProjectData().getRootFolder().getFiles()[0]
    program = f.getReadOnlyDomainObject(me, -1, ConsoleTaskMonitor())
    funcs = [x for x in program.getFunctionManager().getFunctions(True) if not x.isExternal() and not x.isThunk()]
    print("%s: %d functions, open after %.0f s" % (f.getName(), len(funcs), time.time() - t0), flush=True)

    local = threading.local()
    made = []

    def decompiler():
        if not hasattr(local, "d"):
            o = DecompileOptions()
            o.grabFromProgram(program)
            o.setMaxPayloadMBytes(100)
            d = DecompInterface()
            d.setOptions(o)
            d.openProgram(program)
            local.d = d
            local.mon = ConsoleTaskMonitor()
            made.append(d)
        return local.d

    def work(fn):  # same text as GhidraTools.decompile_function
        r = decompiler().decompileFunction(fn, 60, local.mon)
        err = str(r.getErrorMessage() or "")
        df = r.getDecompiledFunction()
        code = err if err else (str(df.getC()) if df is not None else "")
        name = str(fn.getSymbol().getName(True))
        return name, str(fn.getEntryPoint()), code, str(fn.getComment() or "")

    if a.check:
        pick = random.Random(20261223).sample(funcs, a.check)
        with cf.ThreadPoolExecutor(1) as ex:
            t = time.time()
            one = list(ex.map(work, pick))
            t1 = time.time() - t
        with cf.ThreadPoolExecutor(a.workers) as ex:
            t = time.time()
            many = list(ex.map(work, pick))
            t2 = time.time() - t
        bad = [x[1] for x, y in zip(one, many) if x != y]
        print("check: %d functions, %d differ %s; 1 worker %.1f s, %d workers %.1f s"
              % (len(pick), len(bad), bad[:10], t1, a.workers, t2), flush=True)
    else:
        build(a, funcs, work, str(f.getName()))
    for d in made:
        d.dispose()
    program.release(me)
    project.close()
    sys.stdout.flush()
    os._exit(0)


def build(a, funcs, work, prog_name):
    import chromadb
    from chromadb.config import Settings

    t = time.time()
    rows = []
    with cf.ThreadPoolExecutor(a.workers) as ex:
        for i, r in enumerate(ex.map(work, funcs, chunksize=1), 1):
            rows.append(r)
            if i % 10000 == 0:
                print("  %d decompiled, %.0f s" % (i, time.time() - t), flush=True)
    t_dec = time.time() - t
    empty = sum(1 for r in rows if not r[2].strip())
    print("decompile: %d in %.0f s (%.0f/s), %d empty" % (len(rows), t_dec, len(rows) / t_dec, empty), flush=True)

    t = time.time()
    ef = embedder()
    # pad to the longest text of a batch instead of always 256 tokens (the mask makes the result the same), and put
    # texts of like length together, so the many short functions cost little
    texts = [(c if a.plain else embed_text(n, note, c))[:4000] for n, e, c, note in rows]
    order = sorted(range(len(texts)), key=lambda i: len(texts[i]))
    size = 32
    vec = [None] * len(texts)

    def emb(i):
        part = order[i:i + size]
        for k, v in zip(part, ef([texts[k] for k in part])):
            vec[k] = v
    with cf.ThreadPoolExecutor(a.workers) as ex:
        list(ex.map(emb, range(0, len(texts), size)))
    t_emb = time.time() - t
    print("embedding: %.0f s" % t_emb, flush=True)

    t = time.time()
    client = chromadb.PersistentClient(path=str(a.out), settings=Settings(anonymized_telemetry=False))
    name = re.sub(r"[^a-zA-Z0-9._-]", "_", prog_name).strip("._-")
    key = "pyghidra_index_complete"
    col = client.create_collection(name=name, metadata={key: False})
    ids = ["%s-%s" % (n[:50], e) for n, e, c, note in rows]
    for i in range(0, len(rows), 5000):
        s = slice(i, i + 5000)
        col.add(ids=ids[s], documents=[r[2] for r in rows[s]], embeddings=vec[s],
                metadatas=[{"function_name": x, "entry_point": r[1]} for x, r in zip(ids[s], rows[s])])
    col.modify(metadata={key: True, "function_count": len(ids)})
    print("write: %.0f s; collection %s, %d functions, total %.0f s"
          % (time.time() - t, name, col.count(), t_dec + t_emb + time.time() - t), flush=True)


if __name__ == "__main__":
    main()
