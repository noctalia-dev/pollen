#!/usr/bin/env python3
"""Project literal typed desktop widget settings from Noctalia's registry."""
import json,pathlib,re,sys
repo=pathlib.Path(sys.argv[1])
source=(repo/"src/shell/desktop/desktop_widget_settings_registry.cpp").read_text()
trans=json.load(open(repo/"assets/translations/en.json"))
q=lambda x:json.dumps(x,ensure_ascii=False)
def label(k):
    node=trans
    for p in ("desktop-widgets.editor.settings."+k.replace("_","-")).split("."):
        if not isinstance(node,dict) or p not in node:return k.replace("_"," ").capitalize()
        node=node[p]
    return node if isinstance(node,str) else k.replace("_"," ").capitalize()
def human(k):return k.replace("_"," ").replace("-"," ").capitalize()
# Work only in the widget setting spec function; earlier conditions are type discovery.
start=source.find('if (type == "calendar") {')
source=source[start:]
branches=list(re.finditer(r'(?:else )?if \(type == "(\w+)"\) \{',source))
print("// Generated from Noctalia desktop_widget_settings_registry.cpp typed definitions.")
for i,m in enumerate(branches):
    typ=m[1]
    if typ not in {"audio_visualizer","button","calendar","clock","fancy_audio_visualizer","label","media_player","sticker","sysmon","volume","weather"}:continue
    body=source[m.end():branches[i+1].start() if i+1<len(branches) else len(source)]
    used=set()
    for field in re.finditer(r'\b(boolSpec|intSpec|stepperIntSpec|doubleSpec|stringSpec|colorSpec|glyphSpec|selectSpec|segmentedSpec)\(\s*"([^"]+)"\s*(?:,\s*([^\n;]+))?',body):
        kind,key,args=field.groups();args=args or ""
        if key in used:continue
        used.add(key)
        group="Appearance" if any(a in key for a in ("color","font","radius","size","alpha","opacity","spacing","scale")) else "Content"
        prefix=", ".join(map(q,["desktop_widget."+typ+"."+key,"desktop-widget",group,label(key),human(key)+" for this widget."]))+", O::Shell, "
        if kind=="boolSpec":
            v=re.match(r'(true|false)',args)
            if not v:continue
            line=f"toggle({prefix}{v[1]})"
        elif kind in ("intSpec","doubleSpec","stepperIntSpec"):
            v=re.match(r'([-\d.]+)\s*,\s*([-\d.]+)\s*,\s*([-\d.]+)(?:\s*,\s*([-\d.]+))?',args)
            if not v:continue
            n,mn,mx,step=[float(x) for x in (*v.groups()[:3],v[4] or '1')]
            mult=100 if any(abs(x-round(x))>1e-6 for x in (n,mn,mx,step)) else 1
            values=[round(x*mult) for x in (n,mn,mx,step)]
            unit="%" if mult==100 and mx<=5 else " × 0.01" if mult==100 else ""
            if values[3]<1 or not values[1]<=values[0]<=values[2]:continue
            line=f"{'stepper' if kind=='stepperIntSpec' else 'range'}({prefix}{', '.join(map(str,values))}, {q(unit)})"
        elif kind in ("stringSpec","colorSpec","glyphSpec"):
            v=re.match(r'"([^"]*)"',args)
            line=f"{'colorPicker' if kind=='colorSpec' else 'entry'}({prefix}{q(v[1] if v else '')})"
        else:
            # Find the choice list following the selected value.
            tail=body[field.start():field.start()+1800]
            head=re.match(r'\w+\(\s*"[^"]+"\s*,\s*"([^"]*)"\s*,\s*\{',tail,re.S)
            if not head:continue
            choices=re.findall(r'\{"([^"]+)",\s*"desktop-widgets\.editor\.settings\.[^"]+"\}',tail.split("));",1)[0])
            if not choices or head[1] not in choices:continue
            line=f"choice({prefix}{{{','.join(q(human(x)) for x in choices)}}}, {choices.index(head[1])})"
        print("    "+line+",")
