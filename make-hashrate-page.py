#!/usr/bin/env python3
"""Veylorah website: add /hashrate.html (network hashrate by pool) and a "Hashrate" nav link.

Check only (changes nothing):  sudo python3 make-hashrate-page.py --check
Apply:                          sudo python3 make-hashrate-page.py

The page copies the header, styles and footer of index.html, so it matches the site.
It reads /hashrate.json, which the vey-hashrate timer writes every 5 minutes.
Every page that gets a nav link is backed up first as <page>.before-hashrate-page.
"""
import glob
import os
import re
import shutil
import sys

ROOT = os.environ.get("VEY_WEBROOT", "/home/administrator/veylorah/Veylorah-Mainnet-Candidate/website")
CHECK = "--check" in sys.argv
PAGE = "hashrate.html"
LABEL = "Hashrate"
TAG = "hashrate-page"
TITLE = "Network hashrate · Veylorah"

MAIN = r'''<main>
<section class="hero wrap"><div class="eyebrow"><span class="dot"></span> NETWORK</div><h1>Network hashrate.<br><span>Who is mining VEY.</span></h1><p class="intro">Live share of the VEY network hashrate by pool, worked out from this website's own node and the pools' public statistics. Updated every 5 minutes. A healthy network has no single pool or miner near half of the hashrate.</p></section>
<section class="wrap section">
<div class="cards">
<article><span class="tag">NETWORK</span><h3 id="hr-net">…</h3><p class="small">Estimated from the current difficulty (<span id="hr-diff">…</span>) and the 2-minute block target.</p></article>
<article><span class="tag">24-HOUR AVERAGE</span><h3 id="hr-avg">…</h3><p class="small">Average over the last <span id="hr-win">…</span> blocks.</p></article>
<article><span class="tag">HEIGHT</span><h3 id="hr-height">…</h3><p class="small">Last updated <span id="hr-upd">…</span>.</p></article>
</div>
<div id="hr-warn" class="hr-warn" hidden></div>
<p class="eyebrow" style="margin-top:2rem">SHARE OF NETWORK HASHRATE</p>
<div id="hr-bar" class="hr-bar" aria-hidden="true"></div>
<div class="hr-tablewrap"><table class="hr-table"><thead><tr><th>Pool</th><th>Hashrate</th><th>Share</th><th>Blocks (24h)</th><th>Miners</th></tr></thead><tbody id="hr-rows"><tr><td colspan="5">Loading…</td></tr></tbody></table></div>
<p class="small">"Unknown / solo / other pools" is the network hashrate not reported by any pool listed here: solo miners, VEY Wallet one-click miners, P2Pool and pools we do not know about. Pool figures come from each pool's own statistics and can lag by a few minutes. Blocks are counted only where a pool publishes its found blocks.</p>
<p class="eyebrow" style="margin-top:2rem">LAST 48 HOURS</p>
<div class="hr-chartwrap"><svg id="hr-chart" class="hr-chart" viewBox="0 0 800 220" preserveAspectRatio="none" role="img" aria-label="Network hashrate, last 48 hours"></svg></div>
<p class="small" id="hr-reorgs"></p>
<p class="small">Want to help keep VEY decentralised? Mine on a small pool, on P2Pool, or solo with VEY Wallet. See the <a href="/mining-guide.html">mining setup guide</a>.</p>
</section>
<style>
.hr-bar{display:flex;height:22px;border-radius:11px;overflow:hidden;margin:.6rem 0 1rem;background:rgba(127,127,127,.18)}
.hr-bar span{display:block;height:100%}
.hr-tablewrap{overflow-x:auto}
.hr-table{width:100%;border-collapse:collapse;font-size:.95rem}
.hr-table th,.hr-table td{text-align:left;padding:.55rem .6rem;border-bottom:1px solid rgba(127,127,127,.22);white-space:nowrap}
.hr-table th{font-weight:600;opacity:.8}
.hr-dot{display:inline-block;width:.7em;height:.7em;border-radius:50%;margin-right:.5em;vertical-align:baseline}
.hr-hot{color:#e5484d;font-weight:700}
.hr-warn{margin:1rem 0;padding:.8rem 1rem;border-radius:10px;border:1px solid #e5484d;background:rgba(229,72,77,.08)}
.hr-chartwrap{border:1px solid rgba(127,127,127,.22);border-radius:12px;padding:.6rem}
.hr-chart{width:100%;height:220px;display:block}
</style>
<script>
(function(){
var COLORS=["#7c5cff","#22c3a6","#f5a524","#3b82f6","#e5484d","#a855f7","#14b8a6"],GREY="#8a8f98";
function hr(h){if(h==null)return"n/a";var u=["H/s","kH/s","MH/s","GH/s","TH/s"],i=0;while(h>=1000&&i<u.length-1){h/=1000;i++}return h.toFixed(h<10?2:(h<100?1:0))+" "+u[i]}
function pct(x){return x==null?"n/a":x.toFixed(1)+"%"}
function el(id){return document.getElementById(id)}
function esc(s){return String(s).replace(/[&<>"]/g,function(c){return{"&":"&amp;","<":"&lt;",">":"&gt;",'"':"&quot;"}[c]})}
function ago(iso){var s=(Date.now()-Date.parse(iso))/1000;if(isNaN(s))return iso;if(s<90)return"just now";if(s<5400)return Math.round(s/60)+" min ago";return Math.round(s/3600)+" h ago"}
function render(d){
 el("hr-net").textContent=hr(d.network_hashrate);el("hr-avg").textContent=hr(d.network_hashrate_window_avg);
 el("hr-diff").textContent=Number(d.difficulty).toLocaleString();el("hr-win").textContent=d.window_blocks;
 el("hr-height").textContent=Number(d.height).toLocaleString();el("hr-upd").textContent=ago(d.generated);
 var lim=d.share_alert_percent,rows="",bar="",hot=[];
 d.pools.forEach(function(p,i){
  var c=COLORS[i%COLORS.length],s=p.share_percent,b=p.block_share_percent;
  var isHot=(s!=null&&s>lim)||(b!=null&&b>lim);if(isHot)hot.push(p.name);
  if(p.ok&&s>0)bar+='<span style="width:'+Math.min(100,s)+'%;background:'+c+'" title="'+esc(p.name)+" "+pct(s)+'"></span>';
  var name=p.url&&/^(https?:)?\//.test(p.url)?'<a href="'+esc(p.url)+'" rel="noopener">'+esc(p.name)+'</a>':esc(p.name);
  rows+="<tr><td><span class=\"hr-dot\" style=\"background:"+c+"\"></span>"+name+"</td><td>"+(p.ok?hr(p.hashrate):"stats unavailable")+"</td><td"+(isHot?' class="hr-hot"':"")+">"+pct(s)+"</td><td>"+(p.blocks_known?(p.blocks_in_window+" ("+pct(b)+")"):"not published")+"</td><td>"+(p.miners==null?"n/a":p.miners)+"</td></tr>";
 });
 var u=d.unknown;if(u.share_percent>0)bar+='<span style="width:'+u.share_percent+'%;background:'+GREY+'" title="'+esc(u.label)+" "+pct(u.share_percent)+'"></span>';
 rows+='<tr><td><span class="hr-dot" style="background:'+GREY+'"></span>'+esc(u.label)+"</td><td>"+hr(u.hashrate)+"</td><td>"+pct(u.share_percent)+"</td><td>n/a</td><td>n/a</td></tr>";
 el("hr-rows").innerHTML=rows;el("hr-bar").innerHTML=bar;
 var w=el("hr-warn");if(hot.length){w.hidden=false;w.textContent="Warning: "+hot.join(", ")+" has more than "+lim+"% of the network. Please consider mining elsewhere to keep VEY decentralised."}else{w.hidden=true}
 var r=d.recent_reorgs||[];el("hr-reorgs").textContent=r.length?("Recent chain reorganisations seen by this node: "+r.slice(-5).map(function(x){return x.depth+" block(s) at height "+x.fork_height+" ("+x.time.replace("T"," ").replace("Z"," UTC")+")"}).join("; ")+"."):"No chain reorganisations seen recently.";
 chart(d.history||[]);
}
function chart(h){
 var svg=el("hr-chart");if(h.length<2){svg.innerHTML='<text x="400" y="110" text-anchor="middle" fill="currentColor" opacity=".6">Collecting data…</text>';return}
 var t0=h[0].t,t1=h[h.length-1].t,max=0;h.forEach(function(p){if(p.net>max)max=p.net});if(!max)max=1;
 function X(t){return 40+750*(t-t0)/Math.max(1,t1-t0)}function Y(v){return 200-180*v/max}
 var dpath=h.map(function(p,i){return(i?"L":"M")+X(p.t).toFixed(1)+","+Y(p.net).toFixed(1)}).join("");
 var out='<line x1="40" y1="200" x2="790" y2="200" stroke="currentColor" opacity=".25"/><text x="4" y="24" font-size="12" fill="currentColor" opacity=".7">'+hr(max)+'</text><text x="4" y="200" font-size="12" fill="currentColor" opacity=".7">0</text>';
 out+='<path d="'+dpath+'" fill="none" stroke="'+GREY+'" stroke-width="2"/>';
 var names={};h.forEach(function(p){for(var k in(p.pools||{}))names[k]=1});
 Object.keys(names).forEach(function(n,i){var pts=h.filter(function(p){return p.pools&&p.pools[n]!=null});if(pts.length<2)return;
  out+='<path d="'+pts.map(function(p,j){return(j?"L":"M")+X(p.t).toFixed(1)+","+Y(p.pools[n]).toFixed(1)}).join("")+'" fill="none" stroke="'+COLORS[i%COLORS.length]+'" stroke-width="1.6"/>'});
 svg.innerHTML=out;
}
function load(){fetch("/hashrate.json?ts="+Date.now(),{cache:"no-store"}).then(function(r){if(!r.ok)throw 0;return r.json()}).then(render).catch(function(){el("hr-rows").innerHTML='<tr><td colspan="5">Statistics are not available right now. Please try again in a few minutes.</td></tr>'})}
load();setInterval(load,60000);
})();
</script>
</main>'''


def read(p):
    with open(p, encoding="utf-8") as f:
        return f.read()


def write_keep_owner(path, text, like=None):
    like = like or path
    st = os.stat(like) if os.path.exists(like) else None
    tmp = path + ".tmp-" + TAG
    with open(tmp, "w", encoding="utf-8") as f:
        f.write(text)
    if st:
        try:
            os.chown(tmp, st.st_uid, st.st_gid)
        except PermissionError:
            pass
        os.chmod(tmp, st.st_mode & 0o7777)
    os.replace(tmp, path)


def nav_block(s):
    m = re.search(r"<nav\b[^>]*>(.*?)</nav>", s, flags=re.S | re.I)
    return m


def hrefs(block):
    return set(re.findall(r'href="([^"]+)"', block))


def make_link(nav_html, page, label):
    """A nav link in the same style as the existing ones (relative or absolute, same indent)."""
    links = re.findall(r'([ \t]*)<a\b[^>]*href="([^"]+)"[^>]*>', nav_html)
    absolute = any(h.startswith("/") for _, h in links)
    indent = links[-1][0] if links else ""
    href = ("/" if absolute else "") + page
    return href, indent, f'<a href="{href}">{label}</a>'


def add_nav_link(s, page, label, ref_hrefs):
    """Insert the link as the last item of the main nav. Returns (new_text, status)."""
    m = nav_block(s)
    if not m:
        return s, "no <nav>"
    inner = m.group(1)
    if re.search(r'href="/?%s"' % re.escape(page), inner):
        return s, "already linked"
    if ref_hrefs and len(hrefs(inner) & ref_hrefs) < 2:
        return s, "different nav (skipped)"
    href, indent, link = make_link(inner, page, label)
    # Put it before a call-to-action button at the end of the nav, if there is one.
    cta = re.search(r'[ \t]*<a\b[^>]*class="[^"]*(?:cta|btn|button)[^"]*"', inner)
    if cta:
        pos = m.start(1) + cta.start()
        if "\n" in inner:
            new = s[:pos] + indent + link + "\n" + s[pos:]
        else:
            new = s[:pos] + link + s[pos:]
        return new, "nav link added"
    end = m.end(1)
    # keep the line break/indent layout of the existing nav
    before = s[:end]
    tail_ws = re.search(r"(\s*)$", before).group(1)
    if "\n" in tail_ws:
        ins = "\n" + indent + link
        new = before.rstrip() + ins + tail_ws + s[end:]
    else:
        new = before + link + s[end:]
    return new, "nav link added"


def build_page(idx, main, title, page):
    a = idx.find("<main")
    b = idx.find("</main>")
    if a < 0 or b < 0:
        sys.exit("NOTHING CHANGED: could not find <main> ... </main> in index.html")
    head = idx[:a]
    tail = idx[b + len("</main>"):]
    head = re.sub(r"<title>.*?</title>", f"<title>{title}</title>", head, count=1, flags=re.S)
    head = head.replace(' aria-current="page"', "")
    head, _ = add_nav_link(head, page, LABEL, None)
    head = re.sub(r'(<a href="/?%s")>' % re.escape(page), r'\1 aria-current="page">', head, count=1)
    head = re.sub(r'<link rel="canonical" href="[^"]*"',
                  f'<link rel="canonical" href="https://veylorah.co.uk/{page}"', head, count=1)
    head = re.sub(r'(<meta (?:name|property)="(?:og:)?description" content=")[^"]*"',
                  r'\1Live share of the Veylorah network hashrate by mining pool."', head)
    return head + main + tail


def main():
    idx_path = os.path.join(ROOT, "index.html")
    if not os.path.isfile(idx_path):
        sys.exit(f"NOTHING CHANGED: {idx_path} not found (set VEY_WEBROOT)")
    idx = read(idx_path)
    m = nav_block(idx)
    ref = hrefs(m.group(1)) if m else set()
    page_path = os.path.join(ROOT, PAGE)
    html = build_page(idx, MAIN, TITLE, PAGE)
    plan = []
    if os.path.exists(page_path):
        plan.append((page_path, html, "replace " + PAGE + " (backup kept)"))
    else:
        plan.append((page_path, html, "create " + PAGE))
    for p in sorted(glob.glob(os.path.join(ROOT, "*.html"))):
        if os.path.basename(p) == PAGE:
            continue
        s = read(p)
        new, status = add_nav_link(s, PAGE, LABEL, ref)
        print(f"  {os.path.basename(p)}: {status}")
        if new != s:
            plan.append((p, new, "nav link"))
    for path, _, what in plan:
        print(f"  will {what}: {os.path.basename(path)}")
    if CHECK:
        print("CHECK OK. Run again without --check to apply.")
        return
    undo = []
    for path, text, _ in plan:
        if os.path.exists(path):
            bak = path + ".before-" + TAG
            if not os.path.exists(bak):
                shutil.copy2(path, bak)
            undo.append(f"sudo cp -p {bak} {path}")
        else:
            undo.append(f"sudo rm {path}")
        write_keep_owner(path, text, like=path if os.path.exists(path) else idx_path)
    print("DONE.")
    print("To undo:")
    for u in undo:
        print("  " + u)


if __name__ == "__main__":
    main()
