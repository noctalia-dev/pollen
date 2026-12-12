#!/usr/bin/env python3
"""Generate UI definitions for bar/dock from an isolated Noctalia full export.

Usage: snapshot-surfaces.py /path/to/noctalia /path/to/defaults.toml
Run the export against an empty HOME/XDG_CONFIG_HOME, not a user's configuration.
The checked-in result is a mockup catalog; no runtime Noctalia access is required.
"""
import json
import pathlib
import sys
import tomllib

repo = pathlib.Path(sys.argv[1])
defaults = tomllib.load(open(sys.argv[2], "rb"))
translation = json.load(open(repo / "assets/translations/en.json"))["settings"]["schema"]
q = lambda s: json.dumps(s, ensure_ascii=False)
vlist = lambda xs: "{" + ",".join(map(q, xs)) + "}"
# Order follows the existing bar and dock registry groups, not the TOML export order.
bar = {
    "Behavior": "enabled position auto_hide_mode auto_hide_delay_ms show_on_workspace_switch reserve_space auto_hide_reserve_space layer",
    "Layout & spacing": "thickness scale margin_ends margin_edge margin_opposite_edge padding widget_spacing",
    "Shape": "radius radius_top_left radius_top_right radius_bottom_left radius_bottom_right concave_edge_corners border border_width",
    "Effects": "background_opacity compositor_blur shadow contact_shadow panel_overlap",
    "Widget defaults": "font_family font_weight font_scale color icon_color hover_highlight show_tooltip capsule capsule_thickness capsule_radius capsule_fill capsule_foreground capsule_border capsule_border_width capsule_padding capsule_opacity",
    "Widget sections": "start center end",
    "Empty bar space": "dead_zone.click_through",
}
dock = {
    "Behavior": "enabled active_monitor_only auto_hide_mode auto_hide_reveal_delay_ms reserve_space layer show_running show_dots show_instance_count",
    "Layout & spacing": "position icon_size main_axis_padding cross_axis_padding item_spacing margin_ends margin_edge",
    "Launcher": "launcher_position launcher_icon launcher_custom_image launcher_custom_image_colorize",
    "Shape": "radius radius_top_left radius_top_right radius_bottom_left radius_bottom_right concave_edge_corners border border_width",
    "Effects": "background_opacity compositor_blur shadow icon_shadow colorize_icons icon_saturation",
    "Icon focus styling": "magnification magnification_scale active_scale inactive_scale active_opacity inactive_opacity",
    "Pinned applications": "pinned",
}
# Titles & exceptional source keys are resolved explicitly: shared labels in
# translations don't always live under the bar/dock table.
labels = {
    "enabled": "Enabled", "position": "Screen edge", "auto_hide_mode": "Auto-hide",
    "auto_hide_delay_ms": "Hide delay", "auto_hide_reveal_delay_ms": "Reveal delay",
    "show_on_workspace_switch": "Reveal on workspace switch", "reserve_space": "Reserve screen space",
    "auto_hide_reserve_space": "Reserve space only while visible", "layer": "Surface layer",
    "thickness": "Thickness", "scale": "Content scale", "margin_ends": "End margins",
    "margin_edge": "Edge margin", "margin_opposite_edge": "Opposite edge margin",
    "padding": "Content padding", "widget_spacing": "Widget spacing", "radius": "Corner radius",
    "border": "Border color", "border_width": "Border width", "background_opacity": "Background opacity",
    "compositor_blur": "Compositor blur", "contact_shadow": "Contact shadow", "panel_overlap": "Attached panel overlap",
    "font_family": "Font family", "font_weight": "Font weight", "font_scale": "Font scale",
    "color": "Widget text color", "icon_color": "Widget icon color", "capsule": "Widget capsules",
    "start": "Start section", "center": "Center section", "end": "End section", "pinned": "Pinned applications",
    "dead_zone.click_through": "Click through empty bar space",
}
advanced = set("layer auto_hide_reserve_space margin_opposite_edge radius_top_left radius_top_right radius_bottom_left radius_bottom_right border border_width contact_shadow panel_overlap font_family font_weight color icon_color capsule_thickness capsule_radius capsule_fill capsule_foreground capsule_border capsule_border_width capsule_padding capsule_opacity icon_saturation active_scale inactive_scale active_opacity inactive_opacity launcher_custom_image launcher_custom_image_colorize dead_zone.click_through".split())
# Ranges are from the registries/ranges.h; fractional values use percentage or tenth-pixel
# display units in this prototype. This is a UI definition, not a TOML writer.
numeric = {
    "auto_hide_delay_ms": (0,600000,1000," ms",1),
    "auto_hide_reveal_delay_ms": (0,2000,50," ms",1),
    "thickness": (10,120,1," px",1), "scale": (50,400,5,"%",100),
    "margin_ends": (0,500,1," px",1), "margin_edge": (0,100,1," px",1),
    "margin_opposite_edge": (0,100,1," px",1), "padding": (0,80,1," px",1),
    "widget_spacing": (0,32,1," px",1), "radius": (0,80,1," px",1),
    "radius_top_left": (0,80,1," px",1), "radius_top_right": (0,80,1," px",1),
    "radius_bottom_left": (0,80,1," px",1), "radius_bottom_right": (0,80,1," px",1),
    "border_width": (0,200,5," × 0.1 px",10), "background_opacity": (0,100,1,"%",100),
    "panel_overlap": (-2,3,1,"px",1), "font_weight": (100,900,100,"",1),
    "font_scale": (20,250,1,"%",100), "capsule_thickness": (10,100,1,"%",100),
    "capsule_radius": (0,80,1," px",1), "capsule_border_width": (0,80,5," × 0.1 px",10),
    "capsule_padding": (0,48,1," px",1), "capsule_opacity": (0,100,1,"%",100),
    "icon_size": (16,128,1," px",1), "main_axis_padding": (0,100,1," px",1),
    "cross_axis_padding": (0,100,1," px",1), "item_spacing": (0,100,1," px",1),
    "icon_saturation": (0,100,1,"%",100), "magnification_scale": (100,200,5,"%",100),
    "active_scale": (10,175,5,"%",100), "inactive_scale": (10,100,5,"%",100),
    "active_opacity": (0,100,1,"%",100), "inactive_opacity": (0,100,1,"%",100),
}
choices = {"position":["Top","Bottom","Left","Right"],"layer":["Top","Overlay","Auto"],"launcher_position":["None","Start","End"],"auto_hide_mode":["Never","When pointer leaves","When workspace has windows"]}
descriptions = {
    "auto_hide_mode":"Never hide, hide when the pointer leaves, or hide while the active workspace has windows.",
    "start":"Widgets on the leading side of the bar.", "center":"Widgets centered on the bar.",
    "end":"Widgets on the trailing side of the bar.", "pinned":"Desktop entries displayed even when the apps are not running.",
    "dead_zone.click_through":"Allow clicks in empty bar space to reach the window below.",
}
print("// Generated from Noctalia's settings registries and isolated config export full.\n")
for section, groups, data in [("bar",bar,defaults["bar"]["default"]),("dock",dock,defaults["dock"])]:
    page = "panels" if section=="bar" else "dock"
    for group, keys in groups.items():
        for key in keys.split():
            val=data.get(key,{"font_family":"","color":"on_surface","icon_color":"on_surface","capsule_radius":12,"capsule_foreground":"on_surface","capsule_border":"","dead_zone.click_through":False,"auto_hide_mode":"Never"}.get(key))
            key_h=key.replace("_","-")
            tr=translation[section].get(key_h,{})
            if not isinstance(tr,dict):tr={}
            title=labels.get(key,tr.get("label",key.replace("_"," ").capitalize()))
            desc=descriptions.get(key,tr.get("description",title+" for this "+section+"."))
            args=", ".join(map(q,[section+"."+key,page,group,title,desc])) + ", O::Shell, "
            adv="true" if key in advanced else "false"
            if key in choices:
                options=choices[key][:-1] if section=="dock" and key=="layer" else choices[key]
                idx=0 if key=="auto_hide_mode" else options.index(str(val).capitalize())
                call=f"choice({args}{vlist(options)}, {idx}, {adv})"
            elif isinstance(val,bool): call=f"toggle({args}{str(val).lower()}, {adv})"
            elif section=="bar" and key=="margin_ends":
                call=f"length({args}{val}, {adv})"
            elif section=="bar" and key=="capsule_radius":
                call=f"optionalStepper({args}0, 80, {adv})"
            elif key in numeric:
                mn,mx,step,unit,mult=numeric[key]
                kind="range"
                if key in ("auto_hide_delay_ms","auto_hide_reveal_delay_ms") or section=="bar" and key in ("margin_edge","margin_opposite_edge","panel_overlap"):
                    kind="stepper";unit=unit.strip()
                    if key in ("margin_edge","margin_opposite_edge"):mx=4096
                call=f"{kind}({args}{round(val*mult)}, {mn}, {mx}, {step}, {q(unit)}, {adv})"
            elif isinstance(val,list): call=f"list({args}{vlist(val)}, {adv})"
            else:
                kind="colorPicker" if key in ("border","color","icon_color","capsule_fill","capsule_foreground","capsule_border") else "entry"
                call=f"{kind}({args}{q(val if val is not None else '')}, {adv})" 
            print("    "+call+",")
