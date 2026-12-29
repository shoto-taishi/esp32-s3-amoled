#!/usr/bin/env python3
"""Signs a built firmware file, so that orbs accept it as a wireless update.

  release.py new-key KEY.pem                 makes a signing key, and VoiceOrb/update_key.h to match
  release.py sign KEY.pem APP.bin "What is new, in one line"

`sign` writes VoiceOrb-update.bin and VoiceOrb-update.txt next to this folder. Commit both, push a tag
with the name of the version (ORB_NAME in version.h) and then the main branch: orbs read the .txt
from main, and it points to the .bin at that tag.
Keep KEY.pem private and out of the repository. Whoever has it can put firmware on every orb that has
the matching update_key.h; without it, a new key has to be flashed with a cable. Needs `cryptography`.
"""
import base64, hashlib, os, re, sys
from cryptography.hazmat.primitives import hashes, serialization as ser
from cryptography.hazmat.primitives.asymmetric import ec

HOME = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
REPO = os.environ.get('ORB_REPO', '/shoto-taishi/esp32-s3-amoled')


def public(key):
    return key.public_key().public_bytes(ser.Encoding.DER, ser.PublicFormat.SubjectPublicKeyInfo)


def header(key):
    d = public(key)
    return '// The public half of the key that signs updates. Made by host/release.py.\n' + ''.join(
        ', '.join('0x%02x' % b for b in d[i:i + 16]) + ',\n' for i in range(0, len(d), 16))


def new_key(path):
    key = ec.generate_private_key(ec.SECP256R1())
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)      # never replaces a key
    with os.fdopen(fd, 'wb') as f:
        f.write(key.private_bytes(ser.Encoding.PEM, ser.PrivateFormat.PKCS8, ser.NoEncryption()))
    with open(HOME + '/VoiceOrb/update_key.h', 'w') as f:
        f.write(header(key))


def sign(path, app, about, out=HOME):
    key = ser.load_pem_private_key(open(path, 'rb').read(), None)
    if open(HOME + '/VoiceOrb/update_key.h').read() != header(key):
        sys.exit('This key does not match VoiceOrb/update_key.h')
    data = open(app, 'rb').read()
    builds = set(re.findall(rb'ORB-BUILD=(\d+);', data))
    names = set(re.findall(rb'ORB-NAME=([\w.\-]+);', data))
    if data[0] != 0xE9 or len(builds) != 1 or len(names) != 1 or public(key) not in data:
        sys.exit('Not a Voice Orb firmware file with this key: ' + app)
    tag = names.pop().decode()
    if '\n' in about or not about or not re.fullmatch(r'v\d+\.\d+\.\d+(\.rc-\w+)?', tag):
        sys.exit('The description must be one line, and the name like v1.2.3 or v1.2.3.rc-1')
    text = 'voice-orb-update 1\nbuild %d\npath %s/%s/voice-orb/VoiceOrb-update.bin\nsize %d\nsha256 %s\nabout %s\n' % (
        int(builds.pop()), REPO, tag, len(data), hashlib.sha256(data).hexdigest(), about)
    sig = key.sign(text.encode(), ec.ECDSA(hashes.SHA256()))
    with open(out + '/VoiceOrb-update.bin', 'wb') as f:
        f.write(data)
    with open(out + '/VoiceOrb-update.txt', 'w') as f:
        f.write(text + 'sig ' + base64.b64encode(sig).decode() + '\n')
    print(text)


if __name__ == '__main__':
    a = sys.argv[1:]
    if len(a) == 2 and a[0] == 'new-key':
        new_key(a[1])
    elif len(a) in (4, 5) and a[0] == 'sign':
        sign(*a[1:])
    else:
        sys.exit(__doc__)
