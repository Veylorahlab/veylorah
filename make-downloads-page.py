import re, sys, shutil
W="/home/administrator/veylorah/Veylorah-Mainnet-Candidate/website"
idx=open(W+"/index.html",encoding="utf-8").read()
a=idx.find("<main"); b=idx.find("</main>")
if a<0 or b<0: sys.exit("could not find <main> in index.html")
head=idx[:a]; tail=idx[b+len("</main>"):]
head=re.sub(r"<title>.*?</title>","<title>Downloads · Veylorah</title>",head,count=1,flags=re.S)
D="/downloads/wallet/v1.2.0/"
main=f'''<main>
<section class="hero wrap"><div class="eyebrow"><span class="dot"></span> DOWNLOADS</div><h1>Get Veylorah.<br><span>Wallets, node and mining.</span></h1><p class="intro">Everything you need to hold, send and mine VEY. All files are served from this website. Check each file against its checksum before you run it.</p></section>
<section class="wrap section"><p class="eyebrow">VEY WALLET 1.2.0</p><h2>Wallet with one-tap mining.</h2><div class="cards">
<article><span class="tag">ANDROID</span><h3>Android phone</h3><p><a class="btn btn-primary" href="{D}VEY-Wallet-1.2.0-android.apk">Download APK</a></p><p class="small">Open the file on your phone and allow installing from this source when asked. <a href="{D}VEY-Wallet-1.2.0-android.apk.sha256">Checksum</a></p></article>
<article><span class="tag">WINDOWS</span><h3>Windows 10 / 11</h3><p><a class="btn btn-primary" href="{D}VEY-Wallet-1.2.0-windows-x64.msi">Download for Windows</a></p><p class="small">If you see "Windows protected your PC", click More info, then Run anyway.</p></article>
<article><span class="tag">MAC</span><h3>MacBook / iMac</h3><p><a class="btn btn-primary" href="{D}VEY-Wallet-1.2.0-macos-arm64.dmg">Apple chip (M1–M4)</a> <a class="btn btn-ghost" href="{D}VEY-Wallet-1.2.0-macos-x64.dmg">Intel Mac</a></p><p class="small">If it says the app is from an unidentified developer, right-click the app, choose Open, then Open again.</p></article>
<article><span class="tag">LINUX</span><h3>Ubuntu / Debian</h3><p><a class="btn btn-primary" href="{D}vey-wallet_1.2.0_amd64-linux-x64.deb">Download .deb</a></p><p class="small">Install with: sudo apt install ./vey-wallet_1.2.0_amd64-linux-x64.deb</p></article>
</div><p class="small">Desktop checksums: <a href="{D}SHA256SUMS">SHA256SUMS</a>. The installers are not code-signed yet. iPhone app coming soon.</p></section>
<section class="wrap section"><p class="eyebrow">NODE AND COMMAND-LINE WALLET</p><h2>Run your own node.</h2><div class="cards">
<article><span class="tag">VEYLORAH 0.20.0.0</span><h3>Node and CLI wallet</h3><p>Required for post-quantum payments. Linux x86_64, Windows and macOS builds.</p><p><a class="btn btn-primary" href="https://github.com/Veylorahlab/veylorah/releases/tag/v0.20.0.0">Download v0.20.0.0</a></p><p class="small">Every file has its SHA-256 on the release page.</p></article>
<article><span class="tag">MINING</span><h3>Mine with your computer</h3><p>Use one-tap mining in VEY Wallet, join the <a href="https://pool.veylorah.co.uk/">Veylorah pool</a> with XMRig, or mine alone on your own node.</p><p><a class="btn btn-ghost" href="/mining.html">Mining guide</a></p></article>
<article><span class="tag">TRADE</span><h3>Cairnport</h3><p>Peer-to-peer exchange for VEY. Trades happen directly between people and Cairnport holds no funds.</p><p><a class="btn btn-ghost" href="https://github.com/urbangym32/-cairnport-exchange/releases/latest">Cairnport releases</a></p></article>
</div><p class="small">Keep recovery words and private keys offline. This website never asks for them.</p></section>
</main>'''
open(W+"/downloads.html","w",encoding="utf-8").write(head+main+tail)
print("CREATED downloads.html")
for page in ["index.html","mining.html","news.html"]:
    p=W+"/"+page
    try: s=open(p,encoding="utf-8").read()
    except FileNotFoundError: continue
    if 'href="/downloads.html"' in s: print(page,"already linked"); continue
    shutil.copy(p,p+".before-downloads-page")
    m=re.search(r"</nav>",s)
    if m: s=s[:m.start()]+'<a href="/downloads.html">Downloads</a>'+s[m.start():]; print(page,"nav link added")
    else:
        s=s.replace('<a class="btn btn-ghost" href="/news.html">Latest news</a>','<a class="btn btn-ghost" href="/news.html">Latest news</a><a class="btn btn-ghost" href="/downloads.html">Downloads</a>',1); print(page,"no <nav>; button added where possible")
    open(p,"w",encoding="utf-8").write(s)
