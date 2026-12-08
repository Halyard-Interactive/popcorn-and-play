"""client/romfs/ca_main.pem: the certificate authorities that Cloudflare, GitHub and Tailscale use, out of cacert.pem
(Mozilla's, from https://curl.se/docs/caextract.html). The 3DS reads them for every secure connection, and these
take a third of the time. If one of them doesn't do, the app uses all of cacert.pem (client/source/core/net.c).

Run after replacing cacert.pem: python tools/make_ca.py
"""

from pathlib import Path

ROMFS = Path(__file__).resolve().parent.parent / "client" / "romfs"
KEEP = ("ISRG", "GTS Root", "GlobalSign", "DigiCert", "USERTrust", "Sectigo", "COMODO", "SSL.com", "Amazon Root", "Microsoft", "Starfield Services")

lines = (ROMFS / "cacert.pem").read_text("utf-8").splitlines()
out, total = [], 0
for i, line in enumerate(lines):
    if not line.startswith("-----BEGIN"):
        continue
    total += 1
    name = next(x for x in reversed(lines[:i]) if x and not x.startswith(("=", "#", "-----")))
    if name.startswith(KEEP):
        end = lines.index("-----END CERTIFICATE-----", i)
        out += [name, "=" * len(name), *lines[i : end + 1], ""]
(ROMFS / "ca_main.pem").write_text("\n".join(out) + "\n", "utf-8", newline="\n")
print(f"{total} authorities, kept {sum(x.startswith('-----BEGIN') for x in out)}")
