#!/usr/bin/env python3
"""Compare multisig wallets' key images (x*Hp(O), Carrot-aware) with the daemon's spent set."""
import msig_e2e as t
t.start_daemon(); t.start_wallets()
for n in ["A", "B", "C", "D", "E", "E1b", "E2s", "E3a"]:
    t.refresh(n)
    tr = t.w(n, "incoming_transfers", {"transfer_type": "all"}).get("transfers", [])
    nok = [x for x in tr if not x.get("key_image") or set(x["key_image"]) == {"0"}]
    tr = [x for x in tr if x not in nok]  # outputs whose key image is not imported yet
    kis = [x["key_image"] for x in tr]
    st = t.dother("is_key_image_spent", {"key_images": kis})["spent_status"] if kis else []
    mism = [x for x, s in zip(tr, st) if bool(x["spent"]) != (s != 0)]
    pre = sum(1 for x in tr if x["block_height"] < t.V17)
    t.log("KI %s: outputs=%d (pre-fork %d, post-fork %d) wallet-spent=%d daemon-spent=%d mismatches=%d not-yet-imported=%d" % (
        n, len(tr), pre, len(tr) - pre, sum(1 for x in tr if x["spent"]), sum(1 for s in st if s), len(mism), len(nok)))
