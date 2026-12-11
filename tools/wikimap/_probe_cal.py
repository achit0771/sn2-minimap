import json, io, sys

def load(p):
    with io.open(p, 'r', encoding='utf-8') as f:
        return json.load(f)

c = load('calibration.json')
print('TYPE', type(c).__name__)
if isinstance(c, dict):
    for k, v in c.items():
        s = json.dumps(v, ensure_ascii=False)
        print(k, '=', s[:400])
