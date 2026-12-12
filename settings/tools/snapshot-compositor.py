#!/usr/bin/env python3
"""Generate advanced controls for scalar Umbriel schema options (config schema --json)."""
import json,re,pathlib,sys
schema=json.load(open(sys.argv[1]))["options"]
seen=set(re.findall(r'(?:choice|toggle|range|stepper|colorPicker|entry|list)\(\s*"([^"]+)"',pathlib.Path(sys.argv[2]).read_text()))
q=lambda x:json.dumps(x,ensure_ascii=False)
def human(s):
    return s.replace("_"," ").replace("-"," ").capitalize()
groups={"appearance":("appearance","Window decorations"),"layout":("layout","Layout behavior"),
        "animation":("effects","Compositor animation"),"input":("pointer","Input behavior"),
        "workspaces":("workspaces","Workspace behavior"),"overview":("workspaces","Overview"),
        "general":("general","Compositor preferences"),"effects":("effects","Shader effects"),
        "colors":("appearance","Window colors"),"hot_corners":("gestures","Hot corners"),"screencast":("privacy","Screen sharing")}
print("// Generated from Umbriel config schema --json. Scalar keys only.")
for f in schema:
    k=f["path"]; pieces=k.split("."); root=pieces[0]
    if root not in groups or k in seen or "<" in k or "[" in k or "default" not in f:continue
    v=f["default"]
    if v is None:continue
    page,group=groups[root]
    if root=="input" and len(pieces)>2:
        if pieces[1]=="keyboard":page,group="keyboard","Keyboard details"
        elif pieces[1]=="touchpad" and len(pieces)>3 and pieces[2]=="gestures":page,group="gestures",human(pieces[3])
        else:group=human(pieces[1])
    if root=="layout" and len(pieces)>2:group=human(pieces[1])+" layout"
    if root=="appearance" and len(pieces)>2:
        if pieces[1] in ("blur","shadow"):page,group="effects",human(pieces[1])
        else:group=human(pieces[1])
    if root=="animation" and len(pieces)>2:group=human(pieces[1])+" animation"
    if root=="hot_corners":group=human(pieces[1])+" corner"
    if root=="colors" and len(pieces)>2:group=human(pieces[1])+" colors"
    # Decorations are negotiated from the actual compositor; this row is a mock preference.
    title=human(pieces[-1])
    desc=f"{group}: {title.lower()}."
    if k=="appearance.prefer_no_csd":title,desc="Prefer server-side decorations","Let the compositor provide window decorations where supported."
    if k=="general.mod_key":title,desc="Compositor modifier","Default uses Super natively and Alt in a nested session."
    a=", ".join(map(q,[k,page,group,title,desc]))+", O::Compositor, "
    if f["type"]=="bool" and isinstance(v,bool):
        line=f"toggle({a}{str(v).lower()}, true)"
    elif f["type"]=="enum" and v in f.get("values",[]):
        opts=f["values"];line=f"choice({a}{{{','.join(q(human(x)) for x in opts)}}}, {opts.index(v)}, true)"
    elif f["type"]=="int" and isinstance(v,int) and "min" in f and "max" in f and f["max"]<=3600000:
        mn,mx=f["min"],f["max"]
        if not mn<=v<=mx:continue
        if mn==mx:continue
        step=1
        if mx-mn>2000:step=50
        if (v-mn)%step:step=1
        line=f"range({a}{v}, {mn}, {mx}, {step}, {q(' ms' if k.endswith('_ms') else '')}, true)"
    elif f["type"]=="float" and isinstance(v,(float,int)) and "min" in f and "max" in f and abs(f["max"])<=10000:
        mn,mx,n=[round(x*100)for x in(f["min"],f["max"],v)]
        if not mn<=n<=mx or mn==mx:continue
        unit="%" if max(abs(f["min"]),abs(f["max"]))<=5 else " × 0.01"
        line=f"range({a}{n}, {mn}, {mx}, 1, {q(unit)}, true)"
    elif f["type"] in ("string","color") and isinstance(v,str):
        line=f"{'colorPicker' if f['type']=='color' else 'entry'}({a}{q(v)}, true)"
    else:continue
    seen.add(k);print("    "+line+",")
