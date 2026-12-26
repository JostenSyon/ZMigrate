import hashlib, os, sys, tempfile
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "migrate"))
import syscheck as sc

fails = 0


def check(c, msg):
    global fails
    if not c:
        fails += 1
        print("FALLITO:", msg)


def sha(b):
    return hashlib.sha256(b).hexdigest()


def put(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


d = tempfile.mkdtemp()
root, boot, data = os.path.join(d, "root"), os.path.join(d, "a"), os.path.join(d, "data")
rootfs, image, launch, elf = b"R" * 3000000, b"kernel", b"#!/bin/sh\nuno\ndue\n", b"ELF originale"
put(root, rootfs + b"spazio dopo")
put(os.path.join(boot, "Image"), image)
put(os.path.join(data, "ZyperOS", "launch.sh"), launch)
put(os.path.join(data, "ZyperOS", "zyperos.elf"), elf)
system = sc.parse_manifest("file %s %d 0 0 g root.squashfs\nfile %s %d 0 0 g boot/Image\n" % (sha(rootfs), len(rootfs), sha(image), len(image)))
folder = sc.parse_manifest("file %s %d 0 0 g launch.sh\nfile %s %d 0 0 g zyperos.elf\nfile %s 3 0 0 g .card/Licenses/x.txt\nfile %s 1 0 0 g ../fuori\n"
                           % (sha(launch), len(launch), sha(elf), len(elf), sha(b"abc"), sha(b"z")))
check("../fuori" not in folder, "percorsi fuori dalla scheda ignorati")


def run():
    return sc.check([root], [boot], data, system, folder)


check(run() == ("ok", [], []), "scheda originale: ok (%s)" % (run(),))
put(os.path.join(data, "ZyperOS", "launch.sh"), b"#!/bin/sh\nuno\nhook   # zyperos boot.d\ndue\nbt   # Toolbox: Bluetooth\n")
check(run() == ("mod", ["boot", "bt"], []), "righe nostre riconosciute (%s)" % (run(),))
put(os.path.join(data, "ZyperOS", "launch.sh"), b"#!/bin/sh\nuno\nrm -rf x   # altro\ndue\n")
check(run()[0] == "bad" and run()[2] == ["launch.sh"], "riga sconosciuta: diverso")
put(os.path.join(data, "ZyperOS", "launch.sh"), b"#!/bin/sh\nCAMBIATO\nhook   # zyperos boot.d\ndue\n")
check(run()[0] == "bad", "nostra riga piu' altra modifica: diverso")
put(os.path.join(data, "ZyperOS", "launch.sh"), launch)
put(os.path.join(data, "ZyperOS", "zyperos.elf"), b"ELF patchato")
check(run()[0] == "bad", "programma cambiato senza copia originale: diverso")
put(os.path.join(data, "ZyperOS", "zyperos.elf.btorig"), elf)
check(run() == ("mod", ["bt"], []), "patch Toolbox con originale accanto (%s)" % (run(),))
put(os.path.join(boot, "Image"), b"rotto")
check(run()[0] == "bad" and "Image" in run()[2], "kernel diverso")
put(os.path.join(boot, "Image"), image)
put(root, b"X" + rootfs[1:])
check(run()[2] == ["root.squashfs"], "sistema diverso")

print("syscheck: tutto ok" if not fails else "syscheck: %d errori" % fails)
sys.exit(1 if fails else 0)
