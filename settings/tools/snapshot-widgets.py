#!/usr/bin/env python3
"""Generate scalar per-widget fields from Noctalia's typed bar-widget definitions."""
import json, pathlib, re, sys
repo=pathlib.Path(sys.argv[1])
js=json.load(open(repo/"assets/translations/en.json"))
q=lambda s:json.dumps(s,ensure_ascii=False)
def tr(key):
    node=js
    for p in key.split("."):
        if not isinstance(node,dict) or p not in node:return ""
        node=node[p]
    return node if isinstance(node,str) else ""
def human(k):return k.replace("_"," ").replace("-"," ").capitalize()
def balanced(src, start):
    depth=0;quote=False;escape=False
    for i in range(start,len(src)):
        c=src[i]
        if quote:
            if escape:escape=False
            elif c=="\\":escape=True
            elif c=='"':quote=False
        elif c=='"':quote=True
        elif c=="{":depth+=1
        elif c=="}":
            depth-=1
            if not depth:return src[start+1:i]
    return ""
print("// Generated from Noctalia typed WidgetDefinition fields and Options defaults.")
folder=repo/"src/shell/bar/widgets"
for path in sorted(folder.glob("*_widget_definition.cpp")):
    src=path.read_text()
    match=re.search(r'\.type\s*=\s*"([^"]+)"',src)
    if not match:continue
    typ=match[1]
    if typ=="test":continue
    header=path.with_name(path.name.replace("_definition.cpp",".h"))
    if not header.exists():continue
    h=header.read_text()
    # Widget option declarations use default member initializers.
    members={}
    for m in re.finditer(r'^\s*(bool|int|float|double|std::size_t|std::int\w+_t|std::string|ColorSpec|\w+Style|\w+Source|\w+Position|\w+Target|\w+Mode|\w+Display|\w+Stat|\w+Scroll)\s+(\w+)\s*(?:=\s*([^;\n]+))?;',h,re.M):
        members[m[2]]=(m[1],m[3])
    seen=set()
    for m in re.finditer(r'field<&Options::(\w+)>\s*\(\s*\{',src):
        keyblock=balanced(src,m.end()-1)
        key=re.search(r'\.key\s*=\s*"([^"]+)"',keyblock)
        if not key or m[1] not in members:continue
        key=key[1]
        if key in seen:continue
        seen.add(key)
        t,v=members[m[1]]
        presentation=keyblock.split('.presentation',1)[1] if '.presentation' in keyblock else ''
        labelkey=re.search(r'\.labelKey\s*=\s*"([^"]+)"',presentation)
        desckey=re.search(r'\.descriptionKey\s*=\s*"([^"]+)"',keyblock)
        trbase="settings.widgets.settings."+key.replace("_","-")
        label=(tr(labelkey[1]) if labelkey else "") or tr(trbase+".label") or human(key)
        desc=(tr(desckey[1]) if desckey else "") or tr(trbase+".description") or human(key)+" for this widget."
        group="Content"
        if any(x in key for x in ("color","scale","size","opacity","spacing")):group="Appearance"
        if key.startswith(("hide_","show_","enable_","interactive","peek")):group="Behavior"
        a=", ".join(map(q,["widget."+typ+"."+key,"widget",group,label,desc]))+", O::Shell, "
        opts=re.findall(r'\.value\s*=\s*(\w+::\w+)\s*,\s*\.configValue\s*=\s*"([^"]+)"\s*,\s*\.labelKey\s*=\s*"([^"]+)"',keyblock)
        if opts and v in [o[0] for o in opts]:
            vals=[tr(o[2]) or human(o[1]) for o in opts]
            line=f"choice({a}{{{','.join(map(q,vals))}}}, {[o[0] for o in opts].index(v)})"
        elif t=="bool" and v in ("true","false"):line=f"toggle({a}{v})"
        elif t=="std::string":
            if v is None:val=""
            elif re.fullmatch(r'"[^"\\]*"',v):val=v[1:-1]
            else:continue
            line=f"entry({a}{q(val)})"
        elif t=="ColorSpec" and v:
            role=re.search(r'ColorRole::(\w+)',v)
            if not role:continue
            val=re.sub(r'(?<!^)(?=[A-Z])','_',role[1]).lower()
            line=f"colorPicker({a}{q(val)})"
        elif t in ("int","float","double","std::size_t"):
            bounds=[re.search(r'\.'+k+r'\s*=\s*([-\d.]+)F?\s*,',keyblock) for k in ("minValue","maxValue","step")]
            if not all(bounds) or not v or not re.fullmatch(r'[-\d.]+F?',v):continue
            lo,hi,step=[float(b[1])for b in bounds];value=float(v.rstrip("F"))
            mult=100 if any(abs(x-round(x))>1e-6 for x in (lo,hi,step,value)) else 1
            mn,mx,st,n=[round(x*mult)for x in(lo,hi,step,value)]
            if st<=0 or not mn<=n<=mx:continue
            unit="%" if mult==100 and hi<=5 else " × 0.01" if mult==100 else ""
            line=f"range({a}{n}, {mn}, {mx}, {st}, {q(unit)})"
        else:continue
        print("    "+line+",")
