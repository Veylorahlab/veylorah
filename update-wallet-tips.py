import sys
p="/home/administrator/veylorah/Veylorah-Mainnet-Candidate/website/index.html"
s=open(p,encoding="utf-8").read()
r=[("Download from GitHub: <a href=\"/downloads/wallet/v1.2.0/VEY-Wallet-1.2.0-windows-x64.msi\">","Download directly: <a href=\"/downloads/wallet/v1.2.0/VEY-Wallet-1.2.0-windows-x64.msi\">"),
("<a href=\"https://github.com/Veylorahlab/vey-wallet-desktop/releases/tag/v1.2.0\">published checksums</a>","<a href=\"/downloads/wallet/v1.2.0/SHA256SUMS\">published checksums</a>"),
("The installers are not code-signed yet, so Windows and macOS show a warning.","The installers are not code-signed yet, so you may see a warning. On a Mac, if it says the app is from an unidentified developer, right-click the app, choose Open, then Open again. On Windows, if you see \"Windows protected your PC\", click More info, then Run anyway."),
("download the APK (1.2.0)</a>.","download the APK (1.2.0)</a> (<a href=\"/downloads/wallet/v1.2.0/VEY-Wallet-1.2.0-android.apk.sha256\">checksum</a>). Open the file on your phone and allow installing from this source when asked.")]
for a,b in r:
    if s.count(a)!=1: sys.exit("not found once: "+a[:50])
    s=s.replace(a,b)
open(p,"w",encoding="utf-8").write(s); print("UPDATED")
