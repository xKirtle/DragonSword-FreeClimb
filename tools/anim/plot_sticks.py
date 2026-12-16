"""Draw the stick figures recorded in a retarget check.json: per sampled frame, front and side views,
Mixamo source in blue on the left, the game skeleton in red on the right."""
import json, sys
from PIL import Image, ImageDraw
d = json.load(open(sys.argv[1])); par = d['parent']; st = d['sticks']
W, H, S = 260, 300, 1.4
img = Image.new('RGB', (W * len(st), H * 2), 'white')
dr = ImageDraw.Draw(img)
for c, s in enumerate(st):
    for r, (view, (a, b)) in enumerate((('front', (0, 2)), ('side', (1, 2)))):
        ox, oy = c * W + W // 2, r * H + H - 20
        dr.text((c * W + 5, r * H + 5), f"{view} frame {s['frame']}", fill='black')
        for key, col, dx in (('src', (40, 90, 200), -55), ('game', (210, 40, 40), 55)):
            pts = s[key]
            for g, p in pts.items():
                q = pts.get(par.get(g))
                if q:
                    dr.line([(ox + dx + p[a] / S, oy - p[b] / S), (ox + dx + q[a] / S, oy - q[b] / S)], fill=col, width=3)
img.save(sys.argv[2])
