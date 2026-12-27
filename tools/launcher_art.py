"""Draws runtime/launcher_art.png, the launcher's backdrop, and runtime/app.ico: grey flares and red shoes on a red sunburst.
Everything is drawn here from shapes. Needs cairosvg and Pillow (only to change the picture, not to build).
usage: python3 tools/launcher_art.py runtime/launcher_art.png runtime/app.ico"""
import sys, io, math, cairosvg
from PIL import Image
W, H, K = 680, 372, 3                       # launcher size at 100% scaling, and how much finer to draw

GREY, SHADE, DEEP, LIGHT = '#8b8d94', '#74767e', '#5a5c65', '#b9bbc2'
RED, REDDARK, REDLIGHT, BLACK = '#b3151a', '#6d0a10', '#f08a78', '#171214'
def f(d, c, **a): return f"<path d='{d}' fill='{c}' " + ' '.join(f"{k.replace('_', '-')}='{v}'" for k, v in a.items()) + "/>"
def l(d, c, w): return f"<path d='{d}' fill='none' stroke='{c}' stroke-width='{w}' stroke-linecap='round' stroke-linejoin='round'/>"

L = "M300,-120 C312,-40 326,30 330,100 C330,200 312,340 286,508 Q392,538 502,518 C492,400 466,250 441,120 C438,40 430,-40 424,-120 Z"
R = "M462,-120 C478,-40 512,50 538,130 C546,260 536,420 526,570 Q636,592 745,562 C724,430 690,270 654,130 C642,50 630,-40 620,-120 Z"
left = "<g clip-path='url(#cl)'>" + f(L, GREY) \
    + f("M424,-120 C430,-40 438,40 441,120 C466,250 492,400 502,518 L502,545 L466,545 L466,524 C462,400 440,250 412,120 C410,40 402,-40 398,-120 Z", DEEP) \
    + f("M344,112 C350,250 356,400 368,528 L368,545 L466,545 L466,524 C462,400 440,250 412,120 C396,134 368,132 344,112 Z", SHADE) \
    + f("M392,531 C402,470 410,410 408,340 C426,400 436,470 436,528 L436,545 L390,545 L392,531 Z", DEEP, opacity=.55) \
    + l("M336,-120 C342,-40 344,40 344,112 C350,250 356,400 369,545", LIGHT, 4) \
    + f("M330,92 C352,112 392,116 426,96 C396,126 354,124 330,92 Z M346,128 C372,142 402,138 430,118 C408,150 372,154 346,128 Z", DEEP) \
    + f("M289,490 Q392,520 499,499 L502,540 L286,540 Z", DEEP, opacity=.6) + "</g>"
right = "<g clip-path='url(#cr)'>" + f(R, GREY) \
    + f("M462,-120 C478,-40 512,50 538,130 C546,260 536,420 526,570 L526,600 L635,600 L634,580 C622,430 604,260 590,122 C566,50 544,-40 534,-120 Z", SHADE) \
    + f("M462,-120 C478,-40 512,50 538,130 C546,260 536,420 526,570 L526,600 L553,600 L554,575 C560,420 564,260 556,128 C532,50 500,-40 486,-120 Z", DEEP) \
    + f("M668,578 C664,510 652,440 634,380 C664,440 690,510 700,573 L702,600 L668,600 L668,578 Z", SHADE, opacity=.8) \
    + l("M534,-120 C544,-40 566,50 590,122 C604,260 622,430 636,600", LIGHT, 4) \
    + f("M548,126 C580,96 616,82 646,80 C618,92 586,106 548,126 Z M556,150 C584,126 612,114 636,114 C612,124 588,136 556,150 Z", DEEP) \
    + f("M527,551 Q636,572 741,543 L745,600 L526,600 Z", DEEP, opacity=.6) + "</g>"
lshoe = f("M287,556 C330,568 392,560 434,538 L436,558 C396,582 330,590 300,582 C288,578 286,570 289,564 Z", BLACK) \
    + f("M428,520 L486,512 L484,552 L430,556 Z", BLACK) \
    + f("M330,508 C312,530 292,540 288,556 C286,566 292,570 304,572 C350,576 392,564 432,546 L482,540 L484,508 Z", RED) \
    + f("M288,556 C330,566 390,556 430,534 L482,528 L482,540 L432,546 C392,564 350,576 304,572 C292,570 286,566 288,556 Z", REDDARK) \
    + f("M302,548 C310,536 324,528 340,526 C338,538 320,548 302,548 Z", REDLIGHT) \
    + l("M352,520 C362,532 366,546 362,562", REDDARK, 3)
rshoe = f("M636,584 C660,612 706,628 755,614 C758,630 754,640 738,642 C700,646 656,632 636,608 Z", BLACK) \
    + f("M580,570 L644,574 L642,610 L584,606 Z", BLACK) \
    + f("M580,560 L580,588 L640,592 C660,616 700,632 736,630 C752,629 758,620 754,606 C750,590 736,578 720,556 Z", RED) \
    + f("M580,576 L640,580 C664,604 704,620 755,612 C757,622 752,629 736,630 C700,632 660,616 640,592 L580,588 Z", REDDARK) \
    + f("M700,580 C716,582 734,592 740,604 C722,604 706,596 700,580 Z", REDLIGHT) \
    + l("M690,572 C680,584 676,598 680,614", REDDARK, 3)
shadow = "<ellipse cx='390' cy='580' rx='112' ry='11' fill='#7a1408' opacity='.55'/><ellipse cx='668' cy='640' rx='108' ry='11' fill='#7a1408' opacity='.55'/>"

cx, cy, step = 522, 118, math.pi / 18
rays = ''.join(f"<path d='M{cx},{cy} L{cx+900*math.cos(i*step)},{cy+900*math.sin(i*step)} L{cx+900*math.cos((i+.5)*step)},{cy+900*math.sin((i+.5)*step)} Z' fill='#e4502a'/>" for i in range(36))
scene = f"""<clipPath id='cl'><path d='{L}'/></clipPath><clipPath id='cr'><path d='{R}'/></clipPath>
<rect x='-900' y='-900' width='2700' height='2700' fill='#d8351f'/>{rays}
<g transform='matrix(.6,0,0,.6,213,-24)'>{shadow}{lshoe}{rshoe}{left}{right}</g>"""
panel = f"<path d='M0,0 H405 L340,{H} H0 Z' fill='{BLACK}'/><path d='M405,0 h10 L350,{H} h-10 Z' fill='#f4c430'/>"
def render(x, y, w, h, px, extra=''):
    svg = f"<svg xmlns='http://www.w3.org/2000/svg' viewBox='{x} {y} {w} {h}' width='{px}' height='{px * h // w}'>{scene}{extra}</svg>"
    return Image.open(io.BytesIO(cairosvg.svg2png(bytestring=svg.encode()))).convert('RGB')
render(0, 0, W, H, W * K, panel).quantize(128, dither=Image.Dither.NONE).save(sys.argv[1], optimize=True)

if len(sys.argv) > 2:                       # the icon: both legs when there is room, one flare and shoe when small, closer still when tiny
    def icon(n):
        box = (374, 68, 300, 300) if n >= 64 else (522, 213, 154, 154) if n > 32 else (550, 252, 122, 122)
        return render(*box, n * 8).resize((n, n), Image.LANCZOS).convert('RGBA')
    sizes = [256, 128, 96, 64, 48, 40, 32, 24, 20, 16]
    im = [icon(n) for n in sizes]
    im[0].save(sys.argv[2], sizes=[(n, n) for n in sizes], append_images=im[1:])
