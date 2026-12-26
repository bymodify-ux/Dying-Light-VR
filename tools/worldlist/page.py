# page.py - world-list.html: the world list as one local page (search, filters, a "make this a prop" mark). Never published, never in git.
#
#   python tools/worldlist/worldlist.py page
#
# The marks live in the browser (localStorage). "Save the list" writes world-list-wanted.tsv; `worldlist.py wanted <file>` prints the plan of every line.
import json, os

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "world-list.html")
COLS = ["mesh", "skin", "what", "group", "status", "reason", "placed", "maps", "route", "family", "kg", "material", "size", "surface", "risk", "confidence"]
ITEM = ["item", "skin", "name", "category", "drop", "world_mesh", "kg", "confidence"]

def data():
    """{columns, words, rows}: every cell is an index into words, which keeps the file small; a skin '-' is no skin"""
    from worldlist import read
    words, rows = {}, []
    w = lambda s: words.setdefault(s, len(words))
    for r in read("things"): rows.append([w(r[c]) for c in COLS])
    for i in read("items"):
        d = dict.fromkeys(COLS, "")
        d.update(mesh=i["item"], skin="-", what="%s (%s)" % (i["name"] or "no display name", i["category"]), group="inventory item", status="ITEM", placed="0", kg=i["kg"], family=i["family"],
                 reason="an inventory item; world mesh %s; dropping it makes a world object: %s" % (i["world_mesh"] or "none", i["drop"]), route="spawn", confidence=i["confidence"])
        rows.append([w(d[c]) for c in COLS])
    return {"cols": COLS, "words": list(words), "rows": rows}

def html(d):
    # "<" is escaped so no name can end the script element
    return PAGE.replace("/*DATA*/", json.dumps(d, separators=(",", ":"), ensure_ascii=True).replace("<", "\\u003c"))

def main():
    with open(OUT, "w", encoding="utf-8", newline="\n") as f: f.write(html(data()))
    print("wrote %s (%.1f MB); open it in a browser" % (OUT, os.path.getsize(OUT) / 1e6))
    return 0

PAGE = r"""<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1"><title>World list</title>
<style>
:root{color-scheme:light dark;--bg:#f6f6f3;--fg:#1d2023;--dim:#62686e;--line:#d8d9d4;--card:#fff;--acc:#0b6b5c;--warn:#9a4a00}
@media(prefers-color-scheme:dark){:root{--bg:#17191b;--fg:#e6e7e4;--dim:#9ba1a6;--line:#33373a;--card:#1f2224;--acc:#5fc9b4;--warn:#f0a35c}}
*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--fg);font:14px/1.45 system-ui,"Segoe UI",sans-serif}
header{position:sticky;top:0;z-index:2;background:var(--bg);border-bottom:1px solid var(--line);padding:12px 16px}
h1{font-size:17px;margin:0 0 8px}.bar{display:flex;flex-wrap:wrap;gap:8px;align-items:center}
input,select,button{font:inherit;color:inherit;background:var(--card);border:1px solid var(--line);border-radius:5px;padding:6px 9px}
#q{flex:1 1 240px;min-width:0}button{cursor:pointer}button:hover{border-color:var(--acc)}:focus-visible{outline:2px solid var(--acc);outline-offset:1px}
label{display:inline-flex;gap:5px;align-items:center}#count{color:var(--dim);margin-top:8px}
main{padding:0 16px 40px;overflow-x:auto}table{border-collapse:collapse;width:100%;min-width:900px}
th,td{text-align:left;padding:6px 8px;border-bottom:1px solid var(--line);vertical-align:top}th{color:var(--dim);font-weight:600}
td.n,th.n{text-align:right;font-variant-numeric:tabular-nums;white-space:nowrap}td.m{font-family:ui-monospace,Consolas,monospace;font-size:13px;overflow-wrap:anywhere}
tr.r{cursor:pointer}tr.r:hover{background:var(--card)}tr.on td.m{color:var(--acc);font-weight:600}.warn{color:var(--warn)}.dim{color:var(--dim)}
dl{display:grid;grid-template-columns:110px 1fr;gap:3px 12px;margin:4px 0 8px}dt{color:var(--dim)}dd{margin:0;overflow-wrap:anywhere}.note{width:min(480px,100%)}
#more{margin:14px 0}input[type=checkbox]{width:17px;height:17px;accent-color:var(--acc)}
</style></head><body>
<header><h1>World list: every prop and item in the game</h1>
<div class="bar"><input id="q" type="search" placeholder="Search a name, word, family or material" aria-label="Search">
<select id="status" aria-label="Status"></select><select id="group" aria-label="Group"></select><select id="map" aria-label="Map"></select>
<select id="sort" aria-label="Order"><option value="n">Most placed first</option><option value="a">By name</option></select></div>
<div class="bar" style="margin-top:8px"><label><input type="checkbox" id="placed" checked>Only things placed in a map</label>
<label><input type="checkbox" id="nokg">No weight yet</label><label><input type="checkbox" id="mine">Only my marks</label>
<button id="save">Save the list</button><button id="load">Load a list</button><input type="file" id="file" accept=".tsv,.txt" hidden></div>
<div id="count" role="status"></div></header>
<main><table><thead><tr><th>Make it a prop</th><th>Mesh or item</th><th>Skin</th><th>What</th><th>Status</th><th>Group</th><th class="n">Copies</th><th class="n">kg</th><th>Size (m)</th></tr></thead><tbody id="rows"></tbody></table>
<button id="more">Show more</button></main>
<script>
"use strict";
const D=/*DATA*/;
const $=id=>document.getElementById(id),C={};D.cols.forEach((c,i)=>C[c]=i);
const get=(r,c)=>D.words[r[C[c]]],key=r=>get(r,"mesh")+"\t"+get(r,"skin");
const STORE="dlvr-world-list-marks";let marks={},storeOk=true;
try{marks=JSON.parse(localStorage.getItem(STORE)||"{}")}catch(e){storeOk=false}
function keep(){try{localStorage.setItem(STORE,JSON.stringify(marks))}catch(e){storeOk=false}}
const mapsOf=r=>{const o={};get(r,"maps").split(" ").forEach(x=>{const i=x.lastIndexOf(":");if(i>0)o[x.slice(0,i)]=+x.slice(i+1)});return o};
const R=D.rows.map(r=>({r,k:key(r),n:+get(r,"placed")||0,m:mapsOf(r),t:["mesh","skin","what","family","material"].map(c=>get(r,c)).join(" ").toLowerCase()}));
function fill(id,all,vals){$(id).append(new Option(all,""));vals.forEach(v=>$(id).append(new Option(v,v)))}
const uniq=c=>[...new Set(R.map(x=>get(x.r,c)))].sort();
fill("status","Every status",uniq("status"));fill("group","Every group",uniq("group"));fill("map","Every map",[...new Set(R.flatMap(x=>Object.keys(x.m)))].sort());
let hits=[],shown=0;
function el(tag,text,cls){const e=document.createElement(tag);if(text!==undefined)e.textContent=text;if(cls)e.className=cls;return e}
const copies=x=>$("map").value?x.m[$("map").value]||0:x.n;
function count(){let c=0;hits.forEach(x=>c+=copies(x));$("count").textContent=hits.length.toLocaleString("en")+" rows, "+c.toLocaleString("en")+" copies. Marked: "+Object.keys(marks).length+"."+(storeOk?"":" This browser does not keep the marks: use Save the list.")}
function search(){const q=$("q").value.toLowerCase().split(/\s+/).filter(Boolean),s=$("status").value,g=$("group").value,m=$("map").value;
 hits=R.filter(x=>(!s||get(x.r,"status")===s)&&(!g||get(x.r,"group")===g)&&(!m||x.m[m])&&(!$("placed").checked||x.n||(s==="ITEM"||g==="inventory item")||$("mine").checked)&&(!$("nokg").checked||!get(x.r,"kg"))&&(!$("mine").checked||x.k in marks)&&q.every(w=>x.t.includes(w)));
 const byName=(a,b)=>a.k<b.k?-1:a.k>b.k?1:0;hits.sort($("sort").value==="a"?byName:(a,b)=>copies(b)-copies(a)||byName(a,b));
 shown=0;$("rows").replaceChildren();more();count()}
function more(){const f=document.createDocumentFragment();hits.slice(shown,shown+200).forEach(x=>f.append(row(x)));$("rows").append(f);shown=Math.min(shown+200,hits.length);$("more").hidden=shown>=hits.length}
function row(x){const r=x.r,tr=el("tr",undefined,"r"),c=el("input"),td=el("td");c.type="checkbox";c.checked=x.k in marks;c.setAttribute("aria-label","Make "+get(r,"mesh")+" a prop");
 const paint=()=>tr.classList.toggle("on",c.checked);paint();c.onchange=()=>{if(c.checked)marks[x.k]=marks[x.k]||"";else delete marks[x.k];keep();paint();count()};
 td.append(c);tr.append(td);const name=el("td",undefined,"m"),b=el("span",get(r,"mesh"));b.tabIndex=0;b.setAttribute("role","button");b.onkeydown=e=>{if(e.key==="Enter"||e.key===" "){e.preventDefault();open_(x,tr)}};name.append(b);tr.append(name);
 tr.append(el("td",get(r,"skin")),el("td",get(r,"what")),el("td",get(r,"status")),el("td",get(r,"group")),el("td",copies(x).toLocaleString("en"),"n"),el("td",get(r,"kg")||"?","n"),el("td",get(r,"size")));
 if(get(r,"risk"))tr.children[4].append(el("span"," has risks","warn"));
 tr.onclick=e=>{if(e.target!==c)open_(x,tr)};return tr}
function open_(x,tr){const n=tr.nextSibling;if(n&&n.className==="d"){n.remove();return}
 const r=x.r,d=el("tr",undefined,"d"),td=el("td"),dl=el("dl");td.colSpan=9;
 [["Why","reason"],["Route","route"],["Risk","risk"],["Family","family"],["Material","material"],["Surface","surface"],["Maps","maps"],["How sure","confidence"]].forEach(([t,c])=>{if(get(r,c))dl.append(el("dt",t),el("dd",get(r,c),c==="risk"?"warn":""))});
 if(["PROTECTED","STRUCTURE"].includes(get(r,"status")))dl.append(el("dt","Careful"),el("dd","The list says this should stay fixed. A mark is only a wish.","warn"));
 const i=el("input",undefined,"note");i.placeholder="A note (it also marks the row)";i.value=marks[x.k]||"";i.setAttribute("aria-label","Note");
 i.onchange=()=>{if(!i.value&&!(x.k in marks))return;marks[x.k]=i.value.replace(/[\t\r\n]+/g," ");keep();tr.querySelector("input").checked=true;tr.classList.add("on");count()};
 td.append(dl,i);d.append(td);tr.after(d)}
$("save").onclick=()=>{const L=["# mesh\tskin\tnote"];Object.keys(marks).sort().forEach(k=>L.push(k+"\t"+marks[k]));
 const a=el("a");a.href=URL.createObjectURL(new Blob([L.join("\n")+"\n"],{type:"text/tab-separated-values"}));a.download="world-list-wanted.tsv";a.click();setTimeout(()=>URL.revokeObjectURL(a.href),1000)};
$("load").onclick=()=>$("file").click();
$("file").onchange=async e=>{const f=e.target.files[0];if(!f)return;(await f.text()).replace(/^\ufeff/,"").split(/\r?\n/).forEach(l=>{if(!l||l[0]==="#")return;const p=l.split("\t");marks[p[0]+"\t"+(p[1]||"default")]=p[2]||""});keep();e.target.value="";search()};
$("more").onclick=more;let wait;$("q").oninput=()=>{clearTimeout(wait);wait=setTimeout(search,120)};
["status","group","map","sort","placed","nokg","mine"].forEach(i=>$(i).onchange=search);search();
</script></body></html>
"""
