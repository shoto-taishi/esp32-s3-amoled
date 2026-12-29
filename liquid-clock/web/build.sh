#!/bin/bash
# Rebuilds web/index.html. Needs: pip install ziglang
cd "$(dirname "$0")/.." && T=$(mktemp -d)
python3 -m ziglang c++ -target wasm32-wasi -mexec-model=reactor -O3 -fno-exceptions -s host/wasm.cpp LiquidClock/liquid.cpp -o $T/l.wasm
python3 -c "import base64,sys;b=base64.b64encode(open(sys.argv[1],'rb').read()).decode();open('web/index.html','w').write(open('web/page.html').read().replace('@@WASM@@',b));print(len(b))" $T/l.wasm
