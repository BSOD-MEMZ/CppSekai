"""Draw a schematic of the two song-select list view modes from the measured
prefab rects (see SELECT-VIEWMODE.md).

Usage: python .workbuddy/tools/gen_select_viewmode.py
Output: docs/select-viewmode.png  (1920 x 2352)

Rectangles are the absolute 1920x1080 rects measured from
  D:\\Tools\\rea\\work\\jp\\ms_freelive.rects.json   (screen layer 702)
  D:\\Tools\\rea\\work\\jp\\row_rects.txt            (list row 1121)
  rect_resolve.py 1125                              (grid cell 1125)
Jacket art is a placeholder, and prefab text *boxes* are drawn as dashed boxes:
their glyph placement is decided by runtime code (RE.md §5), so drawing fake
sentences inside them would be a lie.
"""
import os
from PIL import Image, ImageDraw, ImageFont

JP = r'D:\Tools\rea\work\jp'
SPR = os.path.join(JP, 'tex_all_sprite')
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT = os.path.join(ROOT, 'docs', 'select-viewmode.png')

W, FH, STRIP, GAP = 1920, 1080, 100, 44

FONT_CANDIDATES = [
    (r'C:\Windows\Fonts\msyh.ttc', 0),
    (r'C:\Windows\Fonts\YuGothM.ttc', 0),
    (r'C:\Windows\Fonts\meiryo.ttc', 0),
]
BG = (237, 237, 242)
INK = (68, 68, 102)
DIM = (128, 128, 148)
PINK = (255, 85, 170)


def font(size):
    for p, idx in FONT_CANDIDATES:
        if os.path.exists(p):
            try:
                return ImageFont.truetype(p, size, index=idx)
            except OSError:
                continue
    return ImageFont.load_default()


F_S, F_M, F_L, F_XL = font(16), font(20), font(26), font(34)


def sprite(name, size):
    p = os.path.join(SPR, name + '.png')
    if not os.path.exists(p):
        return None
    img = Image.open(p).convert('RGBA')
    if size:
        img = img.resize((max(1, int(size[0])), max(1, int(size[1]))), Image.LANCZOS)
    return img


def paste(img, spr, x, y):
    if spr is not None:
        img.paste(spr, (int(round(x)), int(round(y))), spr)


def rrect(d, box, r, fill=None, outline=None, width=1):
    d.rounded_rectangle([int(v) for v in box], radius=r, fill=fill, outline=outline, width=width)


def dashed(d, box, fill=DIM, dash=6, gap=4, width=1):
    x0, y0, x1, y1 = [int(v) for v in box]
    x = x0
    while x < x1:
        d.line([x, y0, min(x + dash, x1), y0], fill=fill, width=width)
        d.line([x, y1, min(x + dash, x1), y1], fill=fill, width=width)
        x += dash + gap
    y = y0
    while y < y1:
        d.line([x0, y, x0, min(y + dash, y1)], fill=fill, width=width)
        d.line([x1, y, x1, min(y + dash, y1)], fill=fill, width=width)
        y += dash + gap


def dim_h(d, x0, x1, y, label, fill=DIM):
    d.line([x0, y, x1, y], fill=fill)
    for x in (x0, x1):
        d.line([x, y - 4, x, y + 4], fill=fill)
    tw = d.textlength(label, font=F_S)
    d.text(((x0 + x1 - tw) / 2, y - 19), label, font=F_S, fill=fill)


def dim_v(d, x, y0, y1, label, fill=DIM):
    d.line([x, y0, x, y1], fill=fill)
    for y in (y0, y1):
        d.line([x - 4, y, x + 4, y], fill=fill)
    d.text((x + 6, (y0 + y1) / 2 - 9), label, font=F_S, fill=fill)


def top_strip(img, d, mode):
    rrect(d, (44, 32, 180, 1048), 10, fill=(226, 226, 234))
    d.text((54, 46), 'MusicSelectUnitTabList', font=F_S, fill=DIM)
    d.text((54, 68), '44,32  136x1016', font=F_S, fill=DIM)

    rrect(d, (196, 28, 956.8, 100), 16, fill=(255, 255, 255))
    paste(img, sprite('icon_search_h34_wh', (34, 34)), 214, 47)
    d.text((262, 38), 'UIPartsSearchField  760.8x72  r16', font=F_M, fill=INK)

    rrect(d, (972, 28, 1172, 100), 28, fill=(255, 255, 255))
    if mode == 'grid':
        icon, label, ix = 'btn_viewList_lgr', 'リスト', 994.8
    else:
        icon, label, ix = 'btn_viewJacket_lgr', 'ジャケット', 996.0
    paste(img, sprite(icon, (29.4, 28)), ix, 50)
    d.text((1042, 40), label, font=F_L, fill=INK)

    d.ellipse([1380.3, 27, 1452.3, 99], fill=(255, 255, 255))
    paste(img, sprite('icon_refine_dbl', (29, 28)), 1401.3, 49)

    rrect(d, (1476.5, 36, 1756.5, 92), 28, fill=(255, 255, 255))
    d.text((1498, 50), 'Dropdown 280x56', font=F_M, fill=INK)
    paste(img, sprite('icon_triangle_wh', (28, 22)), 1700, 53)


def grid_cell(img, d, x, y, selected=False, empty=False):
    box = (x, y, x + 224, y + 224)
    d.rectangle(box, fill=(206, 209, 219) if not empty else (220, 222, 230))
    d.line([x, y, x + 224, y + 224], fill=(186, 189, 200))
    d.line([x + 224, y, x, y + 224], fill=(186, 189, 200))
    if empty:
        d.rectangle([x + 64, y + 64, x + 160, y + 160], outline=DIM, width=2)
        d.text((x + 86, y + 104), 'Empty', font=F_M, fill=DIM)
        return
    rrect(d, (x, y, x + 56, y + 56), 16, fill=(17, 221, 119))
    d.text((x + 12, y + 12), 'Lv', font=F_M, fill=(255, 255, 255))
    paste(img, sprite('btn_fav_gr', (44, 40)), x + 171, y + 11)
    for i, name in enumerate(('3D', '2D', 'Org')):
        rrect(d, (x + 137.1, y + 6 + i * 72, x + 224, y + 6 + i * 72 + 48), 6,
              fill=(255, 255, 255, 225), outline=(200, 200, 212))
        d.text((x + 145, y + 14 + i * 72), name, font=F_S, fill=INK)
    for i in range(5):
        paste(img, sprite('icon_clear', (30, 30)), x + 10 + i * 34, y + 184)
    if selected:
        d.rounded_rectangle([x - 22, y - 22, x + 246, y + 246], radius=8,
                            outline=PINK, width=5)


def draw_grid_frame(img, d):
    d.rectangle([0, 0, W, FH], fill=BG)
    top_strip(img, d, 'grid')

    d.rectangle([206, 0, 1286, FH], outline=(214, 170, 198), width=2)
    x0, y0 = 256.4 + 30, 120
    for r in range(3):
        for c in range(3):
            grid_cell(img, d, x0 + c * 264, y0 + r * 264, selected=(r == 0 and c == 0))

    dim_h(d, x0, x0 + 224, y0 - 16, '224')
    dim_h(d, x0 + 224, x0 + 264, y0 + 232, '40')
    dim_v(d, x0 - 14, y0, y0 + 224, '224')
    dim_h(d, x0, x0 + 264 * 3 - 40, y0 + 3 * 264 - 24, 'pitch 264  (224 + 40)')

    # selected-frame callout, kept outside the grid
    cx, cy = x0 - 22, y0 - 22
    d.line([cx + 268, cy + 134, 1110, cy + 134], fill=PINK, width=2)
    d.text((1116, cy + 96), 'Selected 268x268', font=F_M, fill=PINK)
    d.text((1116, cy + 122), '= cell + 22px on every side', font=F_S, fill=PINK)
    d.text((1116, cy + 146), 'frame_select_r8_wh + 20% white wash', font=F_S, fill=PINK)

    d.text((1116, y0 + 210), 'MusicSelectGridView', font=F_M, fill=INK)
    d.text((1116, y0 + 236), '206,0  1080x1080  SortingOrder 99', font=F_S, fill=INK)
    d.text((1116, y0 + 268), 'GridLayoutGroup on Content', font=F_M, fill=INK)
    for i, line in enumerate((
        'cell 224x224   spacing 40x40',
        'padding L30 R0 T0 B0   UpperLeft',
        'constraint FixedColumnCount = 3',
        'Content @256.4,-62  979.3 wide',
        'FIXED_CELL_COUNT = 18  (6 rows)',
        'RectMask2D softness (1, 88)',
    )):
        d.text((1116, y0 + 296 + i * 24), line, font=F_S, fill=DIM)

    d.text((256, 940), '曲絵铺满整格（224），无内边距/圆角；难度标是左上 56x56 圆角块（bg_base_corner_r16_wh + 难度色）',
           font=F_M, fill=INK)
    d.text((256, 968), 'MVMode 竖条 86.9x220.9 贴右缘（3 条 79x48，prefab 里三条重叠，排布由运行时代码）',
           font=F_M, fill=INK)
    d.text((256, 996), '底部 JacketMusicDifficultyClearStatus 254x46（右挑 30）+ Full 76x32 右下角',
           font=F_M, fill=INK)
    d.text((256, 1024), '右上 FavoriteButton 44x40 @(171,11)；UIPartsCheckBox 60x60 在右上外侧 (176,-10)',
           font=F_M, fill=INK)


def list_row(img, d, y, selected=False):
    x = 212
    if selected:
        d.rectangle([x, y, x + 912, y + 144], fill=PINK)
    d.ellipse([x + 16, y + 24, x + 112, y + 120], fill=INK)
    d.text((x + 42, y + 52), 'Lv96', font=F_M, fill=(0, 255, 221))
    d.rectangle([x + 128, y + 24, x + 224, y + 120], fill=(206, 209, 219))
    d.line([x + 128, y + 24, x + 224, y + 120], fill=(186, 189, 200))
    d.line([x + 224, y + 24, x + 128, y + 120], fill=(186, 189, 200))
    dashed(d, (x + 238, y + 15, x + 855, y + 71), fill=(255, 255, 255))
    d.text((x + 244, y + 26), 'Title 617x56  @(238,15)  fs44', font=F_S, fill=(255, 255, 255))
    dashed(d, (x + 243, y + 70, x + 860, y + 120), fill=(255, 255, 255))
    d.text((x + 250, y + 72), 'C', font=F_S, fill=(255, 255, 255))
    dashed(d, (x + 243, y + 110, x + 860, y + 160), fill=(255, 220, 235))
    d.text((x + 250, y + 112), 'V', font=F_S, fill=(255, 220, 235))
    for i in range(5):
        paste(img, sprite('icon_clear', (38, 38)), x + 241 + i * 39, y + 87.5)
    for i, name in enumerate(('3D', '2D', 'Org')):
        rrect(d, (x + 491 + i * 74, y + 113, x + 559 + i * 74, y + 161), 4,
              fill=(255, 255, 255, 235), outline=(200, 200, 212))
        d.text((x + 499 + i * 74, y + 122), name, font=F_S, fill=INK)
    d.rectangle([x + 16, y + 142, x + 896, y + 146], fill=(255, 255, 255))


def draw_list_frame(img, d):
    d.rectangle([0, 0, W, FH], fill=(104, 108, 126))
    top_strip(img, d, 'list')

    d.rectangle([212, 0, 1124, FH], outline=(255, 255, 255), width=1)
    y0 = 120
    for i in range(4):
        list_row(img, d, y0 + i * 144, selected=(i == 0))
    dim_v(d, 196, y0, y0 + 144, '144')
    dim_h(d, 212, 1124, y0 + 4 * 144 - 34, '912')

    d.text((1150, y0 + 6), 'MusicSelectListContent', font=F_M, fill=(255, 255, 255))
    d.text((1150, y0 + 32), '212,0  912x1080', font=F_S, fill=(255, 255, 255))
    d.text((1150, y0 + 64), 'LoopScrollRect  vertical', font=F_M, fill=(255, 255, 255))
    for i, line in enumerate((
        'verticalSpacing = 0  →  rows stack',
        'row = 912x144, no card, no radius',
        'separator = UnderLine 880x4',
        '  @(16,142)  white 20%',
        'selected = HighlightPanel',
        '  whole 912x144 filled #FF55AA',
        'GuideLine at y=538 (4px #FF55AA)',
        'dashed = Title(y15) / C=Creator(y70)',
        'V=Vocal(y110, box passes 144)',
    )):
        d.text((1150, y0 + 92 + i * 24), line, font=F_S, fill=(210, 210, 225))

    d.text((212, 760), '行内固定顺序：难度圆徽章 96 @(16,24) → 曲絵 96 @(128,24) → 文本块 238 起（宽 617）→ 通关图标 5x38 @(241,87.5) 步距 39',
           font=F_M, fill=(255, 255, 255))
    d.text((212, 790), 'MV 标签 374x62 @(525,75)，单个 68x48 @(491,113)；SekaiCup 176x48 @(443,83)；锁 = 整行 base_wh 黑 50% + 80x92 icon_lock_wh',
           font=F_M, fill=(255, 255, 255))
    d.text((212, 820), '虚线框是 prefab 里的文本矩形（Title/Creator/Vocal）；Vocal 的框越过行底 144，说明字位由 cell 的代码排布，',
           font=F_S, fill=(210, 210, 225))
    d.text((212, 842), '不要照抄这三个 y 值当可见文字位置。',
           font=F_S, fill=(210, 210, 225))


def main():
    H = STRIP + FH + GAP + STRIP + FH + GAP
    img = Image.new('RGB', (W, H), (250, 250, 252))
    d = ImageDraw.Draw(img, 'RGBA')
    d.text((24, 10), '原作选曲界面：两种列表视图（日服 7.1.0 prefab 实测；画布 1920x1080）',
           font=font(30), fill=INK)
    d.text((1610, 20), 'SELECT-VIEWMODE.md', font=F_S, fill=DIM)

    y1 = STRIP
    d.text((24, 62), 'A. ジャケット（封面）视图　MusicListViewMode.Grid = 1', font=F_M, fill=INK)
    f1 = Image.new('RGB', (W, FH), BG)
    draw_grid_frame(f1, ImageDraw.Draw(f1, 'RGBA'))
    img.paste(f1, (0, y1))

    y2 = STRIP + FH + GAP
    d.text((24, y2 - 34), 'B. リスト（列表）视图　MusicListViewMode.List = 0', font=F_M, fill=INK)
    f2 = Image.new('RGB', (W, FH), (104, 108, 126))
    draw_list_frame(f2, ImageDraw.Draw(f2, 'RGBA'))
    img.paste(f2, (0, y2))

    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    img.save(OUT)
    print('wrote', OUT, img.size)


if __name__ == '__main__':
    main()


