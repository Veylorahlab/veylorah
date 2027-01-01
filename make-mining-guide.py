#!/usr/bin/env python3
"""Veylorah website: add /mining-guide.html, ready-made XMRig configs under /downloads/mining/,
and a "Mining setup" nav link.

Check only (changes nothing):  sudo python3 make-mining-guide.py --check
Apply:                          sudo python3 make-mining-guide.py

The page copies the header, styles and footer of index.html, so it matches the site.
Every page that is changed is backed up first as <page>.before-mining-guide.
The configs hold the placeholder YOUR_VEY_ADDRESS; miners put their own address in.
"""
import glob
import hashlib
import json
import os
import re
import shutil
import sys

ROOT = os.environ.get("VEY_WEBROOT", "/home/administrator/veylorah/Veylorah-Mainnet-Candidate/website")
CHECK = "--check" in sys.argv
PAGE = "mining-guide.html"
LABEL = "Mining setup"
TAG = "mining-guide"
TITLE = "Mining setup guide · Veylorah"
DL = "/downloads/mining/"
W = "/downloads/wallet/v1.2.0/"

# ----------------------------------------------------------------------------- XMRig configs
POOL_HOST = "vey.rellik.dev"
POOL_PORT_PROP = 4341
POOL_PORT_SOLO = 4340
P2POOL_STRATUM = "127.0.0.1:3350"
NODE_RPC = "127.0.0.1:58081"


def xmrig_config(os_name, mode):
    cpu = {"enabled": True, "huge-pages": os_name != "macos", "huge-pages-jit": False, "hw-aes": None,
           "priority": None, "memory-pool": False, "yield": True, "max-threads-hint": 75, "asm": True}
    rx = {"init": -1, "init-avx2": -1, "mode": "fast", "1gb-pages": False,
          "rdmsr": os_name != "macos", "wrmsr": os_name != "macos", "cache_qos": False,
          "numa": os_name != "macos", "scratchpad_prefetch_mode": 1}
    if mode == "pool":
        pool = {"algo": "rx/2", "coin": None, "url": f"{POOL_HOST}:{POOL_PORT_PROP}", "user": "YOUR_VEY_ADDRESS",
                "pass": "my-computer", "rig-id": None, "nicehash": False, "keepalive": True, "enabled": True,
                "tls": True, "tls-fingerprint": None, "daemon": False}
    elif mode == "p2pool":
        pool = {"algo": "rx/2", "coin": None, "url": P2POOL_STRATUM, "user": "my-computer", "pass": "x",
                "rig-id": None, "nicehash": False, "keepalive": True, "enabled": True, "tls": False,
                "daemon": False}
    else:
        pool = {"algo": "rx/2", "coin": None, "url": NODE_RPC, "user": "YOUR_VEY_ADDRESS", "pass": "x",
                "rig-id": None, "nicehash": False, "keepalive": False, "enabled": True, "tls": False,
                "daemon": True, "daemon-poll-interval": 1000}
    return {
        "api": {"id": None, "worker-id": None},
        "http": {"enabled": False, "host": "127.0.0.1", "port": 0, "access-token": None, "restricted": True},
        "autosave": True,
        "background": False,
        "colors": True,
        "title": True,
        "randomx": rx,
        "cpu": cpu,
        "opencl": {"enabled": False},
        "cuda": {"enabled": False},
        "donate-level": 0,
        "donate-over-proxy": 0,
        "log-file": None,
        "pools": [pool],
        "print-time": 60,
        "health-print-time": 60,
        "dmi": True,
        "retries": 5,
        "retry-pause": 5,
        "syslog": False,
        "tls": {"enabled": False},
        "user-agent": None,
        "verbose": 0,
        "watch": True,
        "pause-on-battery": True,
        "pause-on-active": False,
    }


CONFIG_FILES = {}
for _os in ("windows", "macos", "linux"):
    for _mode, _name in (("pool", "config-pool.json"), ("p2pool", "config-p2pool.json"), ("solo", "config-solo-local.json")):
        CONFIG_FILES[f"{_os}/{_name}"] = json.dumps(xmrig_config(_os, _mode), indent=4) + "\n"

README_TXT = """VEY mining configs for XMRig
============================

Folders: windows, macos, linux. Each has three files:

  config-pool.json        mine on the community pool vey.rellik.dev (PROP, TLS port 4341)
  config-p2pool.json      mine on your own VEY P2Pool node (127.0.0.1:3350)
  config-solo-local.json  mine solo on your own VEY node (RPC 127.0.0.1:58081)

1. Download XMRig 6.26.0 or newer from https://github.com/xmrig/xmrig/releases and check
   its SHA-256 against the SHA256SUMS file on that page.
2. Pick one config, rename it to config.json and put it next to the xmrig program.
3. Open it in a text editor and replace YOUR_VEY_ADDRESS with your own VEY main address
   (it starts with M). For config-pool.json you can change "my-computer" to a worker name.
4. Start xmrig. Press h to see the hashrate.

VEY uses RandomX v2 ("rx/2"). These configs use fast mode, which needs about 2.5 GB of free
memory. Full guide: https://veylorah.co.uk/mining-guide.html
"""
CONFIG_FILES["README.txt"] = README_TXT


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



MAIN = r'''<main>
<section class="hero wrap"><div class="eyebrow"><span class="dot"></span> MINING SETUP</div><h1>Mine VEY on your computer.<br><span>Windows, Mac and Linux.</span></h1><p class="intro">Step-by-step setup for every way to mine VEY: one-click mining in VEY Wallet, XMRig on a pool, P2Pool, or solo on your own node. Ready-made XMRig configs are below. You only need your own VEY address.</p>
<p><a class="btn btn-primary" href="#wallet">One-click mining</a> <a class="btn btn-ghost" href="#xmrig">XMRig setup</a> <a class="btn btn-ghost" href="#configs">Download configs</a></p></section>

<section class="wrap section" id="before"><p class="eyebrow">BEFORE YOU START</p><h2>What you need.</h2><div class="cards">
<article><span class="tag">ADDRESS</span><h3>Your VEY address</h3><p>Create a wallet in VEY Wallet and copy your <strong>main address</strong> (it starts with <strong>M</strong>). Mining pays to this address. Never share your recovery words; no pool or website needs them.</p></article>
<article><span class="tag">COMPUTER</span><h3>A 64-bit CPU</h3><p>VEY uses RandomX v2, made for ordinary CPUs. Any recent Intel, AMD or Apple chip works. Each mining computer needs about <strong>2.5 GB of free memory</strong> for the fast RandomX mode.</p></article>
<article><span class="tag">SOFTWARE</span><h3>VEY Wallet or XMRig</h3><p>VEY Wallet has mining built in. For more control use <strong>XMRig 6.26.0 or newer</strong>, the open-source CPU miner, with the configs on this page.</p></article>
</div></section>

<section class="wrap section" id="wallet"><p class="eyebrow">EASIEST: ONE-CLICK MINING</p><h2>Mine from VEY Wallet.</h2>
<p>VEY Wallet has mining built in: no commands, no config files.</p>
<ol class="mg-steps">
<li>Download VEY Wallet: <a href="@W@VEY-Wallet-1.2.0-windows-x64.msi">Windows</a> · <a href="@W@VEY-Wallet-1.2.0-macos-arm64.dmg">Mac with Apple chip (M1–M4)</a> · <a href="@W@VEY-Wallet-1.2.0-macos-x64.dmg">Intel Mac</a> · <a href="@W@vey-wallet_1.2.0_amd64-linux-x64.deb">Linux (.deb)</a> · <a href="@W@VEY-Wallet-1.2.0-android.apk">Android</a>. Check it against the <a href="@W@SHA256SUMS">published checksums</a>.</li>
<li>Create a wallet and write down your recovery words on paper.</li>
<li>Open <strong>Mining</strong>. Choose <strong>Solo</strong> (mines on your own node: you keep the whole block reward when you find a block) or <strong>Pool</strong> (smaller, regular payouts).</li>
<li>Choose how many CPU threads to use (see <a href="#threads">Choosing threads</a>) and press <strong>Start</strong>.</li>
</ol>
<p class="small">The installers are not code-signed yet. On Windows, if you see "Windows protected your PC", click More info, then Run anyway. On a Mac, if it says the app is from an unidentified developer, right-click the app, choose Open, then Open again.</p>
</section>

<section class="wrap section" id="xmrig"><p class="eyebrow">XMRIG</p><h2>Download and check XMRig.</h2>
<ol class="mg-steps">
<li>Go to the official XMRig releases page: <a href="https://github.com/xmrig/xmrig/releases" rel="noopener">github.com/xmrig/xmrig/releases</a>. Use <strong>6.26.0 or newer</strong> (older versions cannot mine RandomX v2). Download only from there.</li>
<li>Pick the file for your computer:
<ul><li><strong>Windows:</strong> the file ending in <code>windows-x64.zip</code></li>
<li><strong>Mac with Apple chip (M1–M4):</strong> <code>macos-arm64.tar.gz</code></li>
<li><strong>Intel Mac:</strong> <code>macos-x64.tar.gz</code></li>
<li><strong>Linux:</strong> <code>linux-static-x64.tar.gz</code></li></ul></li>
<li>Check the download. The release page has a <code>SHA256SUMS</code> file. Work out the checksum of your file and make sure it is the same as the line for that file:
<ul><li><strong>Windows (PowerShell):</strong> <code>Get-FileHash .\xmrig-*-windows-x64.zip -Algorithm SHA256</code></li>
<li><strong>Mac (Terminal):</strong> <code>shasum -a 256 xmrig-*-macos-*.tar.gz</code></li>
<li><strong>Linux:</strong> <code>sha256sum xmrig-*-linux-static-x64.tar.gz</code></li></ul>
If it does not match, delete the file and download it again.</li>
</ol>
<p class="small">Antivirus programs often flag any miner, including XMRig, as "unwanted software" because criminals hide miners on other people's computers. That is why you should only ever download it from the official page and check the checksum.</p>
</section>

<section class="wrap section" id="os"><p class="eyebrow">SET UP</p><h2>Set up on your system.</h2><div class="cards">
<article id="windows"><span class="tag">WINDOWS 10 / 11</span><h3>Windows</h3><ol class="mg-steps">
<li>Make a folder <code>C:\xmrig</code>.</li>
<li>Add it to Windows Defender exclusions <em>before</em> you unzip: Start → <strong>Windows Security</strong> → <strong>Virus &amp; threat protection</strong> → Manage settings → <strong>Exclusions</strong> → Add or remove exclusions → Add an exclusion → <strong>Folder</strong> → choose <code>C:\xmrig</code>. (Or in PowerShell as administrator: <code>Add-MpPreference -ExclusionPath "C:\xmrig"</code>.)</li>
<li>Unzip XMRig into <code>C:\xmrig</code>.</li>
<li>Download a config from <a href="@DL@windows/config-pool.json">Windows configs</a>, save it in <code>C:\xmrig</code> as <code>config.json</code>, open it in Notepad and replace <code>YOUR_VEY_ADDRESS</code> with your address.</li>
<li>Right-click <code>xmrig.exe</code> → <strong>Run as administrator</strong> the first time. This lets XMRig turn on large pages (faster). Restart the computer once after that first run for the full speed-up.</li>
</ol></article>
<article id="macos"><span class="tag">MACOS</span><h3>Mac (Apple chip or Intel)</h3><ol class="mg-steps">
<li>Open Terminal and make a folder: <code>mkdir -p ~/xmrig &amp;&amp; cd ~/xmrig</code></li>
<li>Unpack the download you checked: <code>tar -xzf ~/Downloads/xmrig-*-macos-*.tar.gz --strip-components=1</code></li>
<li>Download a config from <a href="@DL@macos/config-pool.json">Mac configs</a>, save it in <code>~/xmrig</code> as <code>config.json</code> and replace <code>YOUR_VEY_ADDRESS</code> with your address.</li>
<li>If macOS blocks it: <code>xattr -d com.apple.quarantine ./xmrig</code></li>
<li>Start: <code>./xmrig</code></li>
</ol><p class="small">Apple chip Macs use the ARM build (<code>macos-arm64</code>); Intel Macs use <code>macos-x64</code>. Macs do not use large pages, so the Mac configs turn them off. Keep the Mac plugged in: the configs pause mining on battery.</p></article>
<article id="linux"><span class="tag">LINUX</span><h3>Ubuntu, Debian and others</h3><ol class="mg-steps">
<li><code>mkdir -p ~/xmrig &amp;&amp; cd ~/xmrig &amp;&amp; tar -xzf ~/Downloads/xmrig-*-linux-static-x64.tar.gz --strip-components=1</code></li>
<li>Turn on large pages (faster): <code>sudo sysctl -w vm.nr_hugepages=1280</code> (add <code>vm.nr_hugepages=1280</code> to <code>/etc/sysctl.conf</code> to keep it after a restart).</li>
<li>Download a config from <a href="@DL@linux/config-pool.json">Linux configs</a>, save it in <code>~/xmrig</code> as <code>config.json</code> and replace <code>YOUR_VEY_ADDRESS</code>.</li>
<li>Start: <code>./xmrig</code> (or <code>sudo ./xmrig</code> so it can also apply its CPU register tweak, worth a few percent on Intel and AMD).</li>
</ol></article>
</div>
<p class="small"><strong>Important:</strong> VEY uses RandomX v2 (<code>rx/2</code>). Mine in <strong>fast mode</strong> (the configs set it). In XMRig 6.26.0, light mode gives wrong RandomX v2 results and every share is rejected, so if XMRig says it is using light mode or cannot allocate the dataset, free up memory (about 2.5 GB) and restart it.</p>
</section>

<section class="wrap section" id="where"><p class="eyebrow">WHERE TO MINE</p><h2>Pool, P2Pool or solo.</h2><div class="cards">
<article id="pool"><span class="tag">POOL</span><h3>Community pool: vey.rellik.dev</h3><p>Run by a VEY community member. Two modes, both 1% fee, TLS:</p><ul><li><strong>PROP</strong> (shared rewards, steady payouts): <code>vey.rellik.dev:4341</code></li><li><strong>SOLO</strong> (you get the whole block when you find one): <code>vey.rellik.dev:4340</code></li></ul><p>Config: <code>config-pool.json</code> (PROP). For SOLO change the port to 4340. Your address is your login; the password field is a worker name. Stats: <a href="https://vey.rellik.dev/" rel="noopener">vey.rellik.dev</a>.</p></article>
<article id="p2pool"><span class="tag">P2POOL · COMING SOON</span><h3>VEY P2Pool (no operator)</h3><p>A decentralised pool: every miner runs their own small P2Pool node next to a VEY node, and there is no pool operator and no pool fee. It is being prepared for VEY and will be announced here when it is live.</p><p>When it is: run your VEY node and P2Pool, then point XMRig at <code>127.0.0.1:3350</code> with <code>config-p2pool.json</code> (your address goes into P2Pool, not XMRig).</p></article>
<article id="solo"><span class="tag">SOLO</span><h3>Solo on your own node</h3><p>Run the VEY node (<a href="https://github.com/Veylorahlab/veylorah/releases/latest" rel="noopener">veylorahd</a>) and let it sync fully. XMRig then asks your node for work directly: <code>config-solo-local.json</code> (daemon mode, <code>127.0.0.1:58081</code>). You keep the whole reward of every block you find, but blocks come less often. The easy way to solo mine is VEY Wallet's <strong>Solo</strong> option.</p></article>
</div>
<p class="small">Spreading hashrate across many pools and solo miners keeps VEY decentralised. See the live share of each pool on the <a href="/hashrate.html">network hashrate</a> page and prefer a smaller pool if one gets close to half of the network.</p>
</section>

<section class="wrap section" id="threads"><p class="eyebrow">CHOOSING THREADS</p><h2>How many CPU threads.</h2>
<ul class="mg-steps">
<li>The configs use up to 75% of your CPU threads (<code>"max-threads-hint": 75</code>), so the computer stays usable. Set 100 on a computer used only for mining, or 50 on a laptop.</li>
<li>RandomX likes cache: about <strong>2 MB of L3 cache per thread</strong>. More threads than your cache allows does not add speed. XMRig picks a sensible number by itself; only lower it, do not raise it above what XMRig chooses.</li>
<li>In VEY Wallet, choose the thread count on the Mining screen. Half of your threads is a good start.</li>
<li>Watch the temperature of laptops and small PCs. If the fans are loud or it gets hot, use fewer threads.</li>
</ul></section>

<section class="wrap section" id="check"><p class="eyebrow">CHECK IT IS WORKING</p><h2>Hashrate and found blocks.</h2><div class="cards">
<article><span class="tag">XMRIG</span><h3>Hashrate</h3><p>Press <strong>h</strong> in the XMRig window. The <code>speed 10s/60s/15m</code> line shows hashes per second. <code>accepted</code> lines mean the pool or node took your work. <code>rejected</code> lines usually mean light mode, an old XMRig, or a wrong address.</p></article>
<article><span class="tag">POOL</span><h3>Pool earnings</h3><p>Open the pool's website and enter your VEY address to see your hashrate, shares and payouts.</p></article>
<article><span class="tag">SOLO</span><h3>Found blocks</h3><p>In solo mode XMRig shows <code>accepted</code> only when your node accepted a block you found. The reward shows in your wallet and unlocks after 60 blocks (about 2 hours). VEY Wallet shows found blocks on its Mining screen.</p></article>
</div></section>

<section class="wrap section" id="configs"><p class="eyebrow">DOWNLOADS</p><h2>Ready-made XMRig configs.</h2>
<p>Save the one you want as <code>config.json</code> next to XMRig and replace <code>YOUR_VEY_ADDRESS</code> with your own address.</p>
<div class="hr-tablewrap"><table class="mg-table"><thead><tr><th></th><th>Pool (vey.rellik.dev)</th><th>P2Pool</th><th>Solo on own node</th></tr></thead><tbody>
<tr><th>Windows</th><td><a href="@DL@windows/config-pool.json" download>config-pool.json</a></td><td><a href="@DL@windows/config-p2pool.json" download>config-p2pool.json</a></td><td><a href="@DL@windows/config-solo-local.json" download>config-solo-local.json</a></td></tr>
<tr><th>Mac</th><td><a href="@DL@macos/config-pool.json" download>config-pool.json</a></td><td><a href="@DL@macos/config-p2pool.json" download>config-p2pool.json</a></td><td><a href="@DL@macos/config-solo-local.json" download>config-solo-local.json</a></td></tr>
<tr><th>Linux</th><td><a href="@DL@linux/config-pool.json" download>config-pool.json</a></td><td><a href="@DL@linux/config-p2pool.json" download>config-p2pool.json</a></td><td><a href="@DL@linux/config-solo-local.json" download>config-solo-local.json</a></td></tr>
</tbody></table></div>
<p class="small"><a href="@DL@README.txt">README.txt</a> · <a href="@DL@SHA256SUMS">SHA256SUMS</a> for these files. Donations to the XMRig developers are set to 0% in these configs; you can raise <code>"donate-level"</code> if you want to support them.</p>
<p class="small">Keep recovery words and private keys offline. This website, pools and miners never need them.</p>
</section>
<style>
.mg-steps{line-height:1.6;padding-left:1.3rem}
.mg-steps li{margin:.35rem 0}
.mg-steps code,.section p code,.section td code{font-size:.9em;padding:.05em .35em;border-radius:5px;background:rgba(127,127,127,.15);word-break:break-all}
.mg-table{width:100%;border-collapse:collapse;font-size:.95rem}
.mg-table th,.mg-table td{text-align:left;padding:.55rem .6rem;border-bottom:1px solid rgba(127,127,127,.22);white-space:nowrap}
.hr-tablewrap{overflow-x:auto}
</style>
</main>'''.replace("@DL@", DL).replace("@W@", W)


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
                  r'\1How to mine VEY on Windows, Mac and Linux, with ready-made XMRig configs."', head)
    return head + main + tail


def self_sha256():
    with open(os.path.abspath(__file__), "rb") as f:
        return hashlib.sha256(f.read()).hexdigest()


def main():
    print(f"make-mining-guide.py sha256 {self_sha256()}")
    idx_path = os.path.join(ROOT, "index.html")
    if not os.path.isfile(idx_path):
        sys.exit(f"NOTHING CHANGED: {idx_path} not found (set VEY_WEBROOT)")
    idx = read(idx_path)
    m = nav_block(idx)
    ref = hrefs(m.group(1)) if m else set()
    plan = []
    page_path = os.path.join(ROOT, PAGE)
    plan.append((page_path, build_page(idx, MAIN, TITLE, PAGE),
                 ("replace " if os.path.exists(page_path) else "create ") + PAGE))
    for p in sorted(glob.glob(os.path.join(ROOT, "*.html"))):
        if os.path.basename(p) == PAGE:
            continue
        s = read(p)
        new, status = add_nav_link(s, PAGE, LABEL, ref)
        print(f"  {os.path.basename(p)}: {status}")
        if new != s:
            plan.append((p, new, "nav link"))
    dl_dir = os.path.join(ROOT, DL.strip("/"))
    sums = []
    for rel, text in CONFIG_FILES.items():
        path = os.path.join(dl_dir, rel)
        plan.append((path, text, ("replace " if os.path.exists(path) else "create ") + DL + rel))
        sums.append(f"{hashlib.sha256(text.encode()).hexdigest()}  {rel}")
    plan.append((os.path.join(dl_dir, "SHA256SUMS"), "\n".join(sums) + "\n", "write " + DL + "SHA256SUMS"))
    for path, _, what in plan:
        print(f"  will {what}")
    if CHECK:
        print("CHECK OK. Run again without --check to apply.")
        return
    undo = []
    web_st = os.stat(ROOT)
    for path, text, _ in plan:
        d = os.path.dirname(path)
        if not os.path.isdir(d):
            os.makedirs(d, exist_ok=True)
            for dd in (dl_dir, d):
                try:
                    os.chown(dd, web_st.st_uid, web_st.st_gid)
                    os.chmod(dd, 0o755)
                except (PermissionError, FileNotFoundError):
                    pass
        if os.path.exists(path):
            if path.endswith(".html"):
                bak = path + ".before-" + TAG
                if not os.path.exists(bak):
                    shutil.copy2(path, bak)
                undo.append(f"sudo cp -p {bak} {path}")
        elif path.endswith(".html"):
            undo.append(f"sudo rm {path}")
        write_keep_owner(path, text, like=path if os.path.exists(path) else idx_path)
    undo.append(f"sudo rm -r {dl_dir}")
    print("DONE. Page: https://veylorah.co.uk/" + PAGE)
    print("To undo:")
    for u in undo:
        print("  " + u)


if __name__ == "__main__":
    main()
