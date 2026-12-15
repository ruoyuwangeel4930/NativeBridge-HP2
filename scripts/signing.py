"""Create a private signing identity once. Never replace an existing identity."""
import hashlib
import os
from pathlib import Path
import secrets
import subprocess
import tempfile


def prepare(store: Path) -> None:
    if store.is_symlink():
        raise ValueError("The signing directory cannot be a symlink.")
    if store.exists():
        for path in (store, store / "secret", store / "local.p12"):
            if path.is_symlink() or not path.exists() or path.stat().st_uid != os.getuid() or path.stat().st_mode & 0o077:
                raise ValueError(f"Incomplete or insecure signing directory. Restore your backup of {store}.")
        return

    store.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=store.parent) as tmp:
        work = Path(tmp)
        key = work / "local.p12"
        secret = work / "secret"
        secret.write_text(secrets.token_hex(32) + "\n", encoding="ascii")
        secret.chmod(0o600)
        common = ["-keystore", key, "-storetype", "PKCS12", "-storepass:file", secret, "-alias", "local"]
        subprocess.run(["keytool", "-genkeypair", *common, "-keyalg", "RSA", "-keysize", "3072",
                        "-validity", "10000", "-dname", "CN=NativeBridge Local Build", "-noprompt"], check=True)
        key.chmod(0o600)
        cert = subprocess.check_output(["keytool", "-exportcert", *common])
        pin = work / "certificate.sha256"
        pin.write_text(hashlib.sha256(cert).hexdigest() + "\n", encoding="ascii")
        pin.chmod(0o600)
        # Rename the complete directory only after keytool can read the key back.
        if store.exists() or store.is_symlink():
            raise ValueError("Another build created a signing directory. Retry the build.")
        work.rename(store)
    print(f"New Android signing identity created. Back up this entire directory privately: {store}", flush=True)
