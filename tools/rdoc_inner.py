# Runs INSIDE qrenderdoc.exe --python (RenderDoc 1.47's embedded Python 3.8), started by rdoc_export.py on a hidden
# desktop. rdoc_export.py prepends `ARGS = {...}` to a copy of this file. Writes into ARGS["out"]:
#   draws.json     every action (draw / dispatch / clear / copy / present) with its marker path; for draws and dispatches:
#                  shaders (hash, name), bound SRVs / UAVs / samplers, constant buffers (variables + raw-bytes hash),
#                  output targets, depth target, blend / depth-stencil / rasterizer state, topology, counts
#   draws.txt      one line per draw (eid, markers, VS / PS hash, SRV names, RT) for grep / diff
#   shaders\<hash>.txt (disassembly) + .bin (bytecode), cbuffers\<hash>.bin (raw CB bytes),
#   textures\<id>_<name>.png (each bound SRV texture once, mip 0), targets\<id>_eid<N>.png (each RT at its last draw)
#   summary.json   counts, frame info, timing; log.txt
import json, os, sys, time, hashlib, traceback
import renderdoc as rd

OUT = ARGS["out"]
LOG = open(os.path.join(OUT, "log.txt"), "w")


def log(*a):
    LOG.write(" ".join(str(x) for x in a) + "\n"); LOG.flush()


def done(code):
    LOG.close()
    sys.exit(code)  # SystemExit: qrenderdoc quits without opening its UI


def h16(b):
    return hashlib.sha1(bytes(b)).hexdigest()[:16]


def plain(o, depth=0):
    """SWIG object -> JSON (public non-callable attributes), enums as text."""
    if isinstance(o, int) and type(o) not in (int, bool):
        return str(o).split(".")[-1]  # IntEnum / IntFlag: its name
    if o is None or isinstance(o, (bool, int, float, str)):
        return o
    if isinstance(o, (list, tuple)) or (hasattr(o, "__len__") and hasattr(o, "__getitem__") and not hasattr(o, "keys")):
        try:
            return [plain(o[i], depth + 1) for i in range(min(len(o), 64))]
        except Exception:
            pass
    if depth > 3:
        return str(o)
    if type(o).__name__ == "ResourceId":
        return str(int(o))
    names = [n for n in dir(o) if not n.startswith("_") and n not in ("this", "thisown")]
    if not names or hasattr(o, "name") and isinstance(getattr(o, "name", None), str) and type(o).__name__.endswith(("Type", "Op", "Func", "Mode", "Stage", "Topology")):
        return str(o)
    d = {}
    for n in names:
        try:
            v = getattr(o, n)
        except Exception:
            continue
        if callable(v):
            continue
        try:
            d[n] = plain(v, depth + 1)
        except Exception as e:
            d[n] = "<%s>" % e
    return d if d else str(o)


def main():
    t0 = time.time()
    cap = rd.OpenCaptureFile()
    res = cap.OpenFile(ARGS["rdc"], "", None)
    if res != rd.ResultCode.Succeeded:
        log("OpenFile failed:", res); done(3)
    if cap.LocalReplaySupport() != rd.ReplaySupport.Supported:
        log("no local replay support"); done(4)
    res, ctl = cap.OpenCapture(rd.ReplayOptions(), None)
    if res != rd.ResultCode.Succeeded:
        log("OpenCapture failed:", res); done(5)
    log("opened in %.1f s" % (time.time() - t0))
    sf = ctl.GetStructuredFile()
    texs = {int(t.resourceId): t for t in ctl.GetTextures()}
    bufs = {int(b.resourceId): b for b in ctl.GetBuffers()}
    names = {int(r.resourceId): r.name for r in ctl.GetResources()}
    for sub in ("shaders", "cbuffers", "textures", "targets"):
        os.makedirs(os.path.join(OUT, sub), exist_ok=True)

    def rname(rid):
        i = int(rid)
        return names.get(i, str(i))

    def texinfo(rid):
        t = texs.get(int(rid))
        if not t:
            b = bufs.get(int(rid))
            return {"id": str(int(rid)), "name": rname(rid), "buffer": bool(b), "bytes": b.length if b else None}
        return {"id": str(int(rid)), "name": rname(rid), "w": t.width, "h": t.height, "d": t.depth, "mips": t.mips,
                "arraysize": t.arraysize, "format": t.format.Name(), "dim": t.dimension}

    actions = []

    def walk(lst, path):
        for a in lst:
            nm = a.GetName(sf)
            if a.flags & rd.ActionFlags.PushMarker or a.children:
                if a.flags & (rd.ActionFlags.Drawcall | rd.ActionFlags.Dispatch):
                    actions.append((a, path))
                walk(a.children, path + [nm])
            else:
                actions.append((a, path))

    walk(ctl.GetRootActions(), [])
    log("actions:", len(actions))
    stages = [("vs", rd.ShaderStage.Vertex), ("hs", rd.ShaderStage.Hull), ("ds", rd.ShaderStage.Domain),
              ("gs", rd.ShaderStage.Geometry), ("ps", rd.ShaderStage.Pixel), ("cs", rd.ShaderStage.Compute)]
    targets = ctl.GetDisassemblyTargets(True)
    dis_target = targets[0] if targets else ""
    shaders_done, cbs_done, tex_done = set(), set(), set()
    last_rt = {}
    out, lines = [], []
    max_draws = ARGS.get("max_draws") or 0
    ndraw = 0
    for a, path in actions:
        e = {"eid": a.eventId, "action": a.actionId, "name": a.GetName(sf), "markers": path,
             "flags": str(a.flags).replace("ActionFlags.", "")}
        isdraw = bool(a.flags & rd.ActionFlags.Drawcall)
        isdisp = bool(a.flags & rd.ActionFlags.Dispatch)
        if isdraw:
            e.update(indices=a.numIndices, instances=a.numInstances, indexOffset=a.indexOffset, baseVertex=a.baseVertex,
                     vertexOffset=a.vertexOffset)
        if (isdraw or isdisp) and (not max_draws or ndraw < max_draws):
            ndraw += 1
            try:
                ctl.SetFrameEvent(a.eventId, True)
                p = ctl.GetPipelineState()
                pipe = p.GetComputePipelineObject() if isdisp else p.GetGraphicsPipelineObject()
                sh = {}
                for key, st in stages:
                    if (key == "cs") != isdisp:
                        continue
                    refl = p.GetShaderReflection(st)
                    if refl is None:
                        continue
                    code = bytes(refl.rawBytes)
                    hs = h16(code)
                    s = {"hash": hs, "id": str(int(p.GetShader(st))), "name": rname(p.GetShader(st)),
                         "entry": p.GetShaderEntryPoint(st), "srv": [], "uav": [], "samplers": [], "cb": []}
                    if hs not in shaders_done:
                        shaders_done.add(hs)
                        open(os.path.join(OUT, "shaders", hs + ".bin"), "wb").write(code)
                        try:
                            open(os.path.join(OUT, "shaders", hs + ".txt"), "w").write(
                                ctl.DisassembleShader(pipe, refl, dis_target))
                        except Exception as ex:
                            log("disassembly", hs, ex)
                    for u in p.GetReadOnlyResources(st, True):
                        rid = u.descriptor.resource
                        if int(rid) == 0:
                            continue
                        r = texinfo(rid)
                        r["slot"] = u.access.index
                        try:
                            r["var"] = refl.readOnlyResources[u.access.index].name
                        except Exception:
                            pass
                        s["srv"].append(r)
                        if ARGS.get("textures", True) and int(rid) in texs and int(rid) not in tex_done:
                            tex_done.add(int(rid))
                            ts = rd.TextureSave()
                            ts.resourceId = rid
                            ts.destType = rd.FileType.PNG
                            ts.mip = 0
                            ts.slice.sliceIndex = 0
                            ts.alpha = rd.AlphaMapping.Preserve
                            fn = "%s_%s.png" % (int(rid), "".join(c if c.isalnum() or c in "-_." else "_" for c in rname(rid))[:60])
                            ctl.SaveTexture(ts, os.path.join(OUT, "textures", fn))
                            r["png"] = "textures\\" + fn
                    for u in p.GetReadWriteResources(st, True):
                        if int(u.descriptor.resource):
                            r = texinfo(u.descriptor.resource); r["slot"] = u.access.index; s["uav"].append(r)
                    for u in p.GetSamplers(st, True):
                        try:
                            sm = u.sampler
                            s["samplers"].append({"slot": u.access.index, "filter": plain(sm.filter), "address": [
                                str(sm.addressU), str(sm.addressV), str(sm.addressW)], "maxAniso": sm.maxAnisotropy,
                                "mipBias": sm.mipBias})
                        except Exception as ex:
                            s["samplers"].append({"slot": u.access.index, "error": str(ex)})
                    for i, cbr in enumerate(refl.constantBlocks):
                        u = p.GetConstantBlock(st, i, 0)
                        d = u.descriptor
                        c = {"slot": i, "name": cbr.name, "buffer": rname(d.resource), "offset": d.byteOffset,
                             "size": d.byteSize}
                        if int(d.resource):
                            n = min(d.byteSize, cbr.byteSize) if getattr(cbr, "byteSize", 0) else d.byteSize
                            raw = ctl.GetBufferData(d.resource, d.byteOffset, n)
                            c["raw"] = h16(raw)
                            if c["raw"] not in cbs_done:
                                cbs_done.add(c["raw"])
                                open(os.path.join(OUT, "cbuffers", c["raw"] + ".bin"), "wb").write(bytes(raw))
                            vs = []
                            def flat(vl, pre=""):
                                for v in vl:
                                    if v.members:
                                        flat(v.members, pre + v.name + ".")
                                    else:
                                        n = v.rows * v.columns
                                        vs.append([pre + v.name, [round(x, 6) for x in list(v.value.f32v)[:n]]])
                            flat(ctl.GetCBufferVariableContents(pipe, p.GetShader(st), st, p.GetShaderEntryPoint(st),
                                                                 i, d.resource, d.byteOffset, d.byteSize))
                            c["vars"] = vs
                        s["cb"].append(c)
                    sh[key] = s
                e["shaders"] = sh
                if isdraw:
                    e["topology"] = str(p.GetPrimitiveTopology())
                    rts = [x.resource for x in p.GetOutputTargets() if int(x.resource)]
                    e["rt"] = [texinfo(r) for r in rts]
                    dt = p.GetDepthTarget()
                    e["depth"] = texinfo(dt.resource) if int(dt.resource) else None
                    for r in rts:
                        last_rt[int(r)] = a.eventId
                    d11 = ctl.GetD3D11PipelineState()
                    if d11:
                        om = d11.outputMerger
                        e["blend"] = plain(om.blendState)
                        e["depthStencil"] = plain(om.depthStencilState)
                        e["raster"] = plain(d11.rasterizer.state)
                        e["viewport"] = plain(d11.rasterizer.viewports[0]) if d11.rasterizer.viewports else None
            except Exception as ex:
                e["error"] = traceback.format_exc()[-600:]
                log("eid", a.eventId, ex)
        out.append(e)
        if isdraw or isdisp:
            ps = e.get("shaders", {}).get("ps", {}) or e.get("shaders", {}).get("cs", {})
            vsh = e.get("shaders", {}).get("vs", {})
            lines.append("%6d %-40s %-28s vs %s ps %s srv [%s] rt [%s]" % (
                a.eventId, "/".join(path)[-40:], e["name"][:28], vsh.get("hash", "-"), ps.get("hash", "-"),
                ", ".join(r.get("name", "") for r in ps.get("srv", [])), ", ".join(r["name"] for r in e.get("rt", []))))
    if ARGS.get("targets", True):
        for rid, eid in sorted(last_rt.items()):
            try:
                ctl.SetFrameEvent(eid, True)
                ts = rd.TextureSave()
                ts.resourceId = texs[rid].resourceId
                ts.destType = rd.FileType.PNG
                ts.mip = 0
                ts.alpha = rd.AlphaMapping.Discard
                ctl.SaveTexture(ts, os.path.join(OUT, "targets", "%d_eid%d.png" % (rid, eid)))
            except Exception as ex:
                log("target", rid, ex)
    json.dump(out, open(os.path.join(OUT, "draws.json"), "w"), indent=1)
    open(os.path.join(OUT, "draws.txt"), "w").write("\n".join(lines) + "\n")
    fi = ctl.GetFrameInfo()
    summary = {"rdc": ARGS["rdc"], "actions": len(out), "draws_exported": ndraw, "shaders": len(shaders_done),
               "cbuffers": len(cbs_done), "textures": len(tex_done), "targets": len(last_rt),
               "frame": plain(fi), "api": str(ctl.GetAPIProperties().pipelineType), "seconds": round(time.time() - t0, 1)}
    json.dump(summary, open(os.path.join(OUT, "summary.json"), "w"), indent=1)
    log("done", json.dumps({k: v for k, v in summary.items() if k != "frame"}))
    ctl.Shutdown()
    cap.Shutdown()


try:
    main()
    done(0)
except SystemExit:
    raise
except Exception:
    log(traceback.format_exc())
    done(1)
