#!/usr/bin/env python3
"""Create small demo books in samples/ (EPUB, TXT, Markdown, HTML, FB2, CBZ)."""
import base64, io, os, zipfile, textwrap
from PIL import Image, ImageDraw, ImageFont, ImageFilter

OUT = 'samples'
os.makedirs(OUT, exist_ok=True)
SERIF_B = '/usr/share/fonts/opentype/noto/NotoSerifCJK-Bold.ttc'
SERIF_R = '/usr/share/fonts/opentype/noto/NotoSerifCJK-Regular.ttc'
SANS_B = '/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc'
SANS_R = '/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc'

def font(path, size):
    try:
        return ImageFont.truetype(path, size, index=2)
    except Exception:
        try:
            return ImageFont.truetype(path, size)
        except Exception:
            return ImageFont.load_default()

def gradient(w, h, top, bot):
    img = Image.new('RGB', (w, h))
    px = img.load()
    for y in range(h):
        t = y / max(1, h - 1)
        c = tuple(int(top[i] + (bot[i] - top[i]) * t) for i in range(3))
        for x in range(w):
            px[x, y] = c
    return img

def cover_image(w, h, title, author, c_top, c_bot, accent=(255, 216, 102)):
    img = gradient(w, h, c_top, c_bot).convert('RGBA')
    deco = Image.new('RGBA', (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(deco)
    # soft circles
    for (cx, cy, r, a) in [(w*0.82, h*0.18, w*0.34, 34), (w*0.88, h*0.15, w*0.22, 24), (w*0.1, h*0.92, w*0.4, 22)]:
        d.ellipse([cx-r, cy-r, cx+r, cy+r], fill=(255, 255, 255, a))
    # botanical arcs / lines
    d.arc([w*0.56, h*0.58, w*1.15, h*1.12], 180, 300, fill=accent + (170,), width=max(2, w // 110))
    d.arc([w*0.64, h*0.66, w*1.07, h*1.05], 180, 300, fill=(255, 255, 255, 90), width=max(1, w // 180))
    img = Image.alpha_composite(img, deco)
    d = ImageDraw.Draw(img)
    # top label
    f_small = font(SANS_R, max(14, w // 28))
    d.text((w*0.1, h*0.09), '拾 叶 文 库  ·  LEAFREAD EDITION', font=f_small, fill=(255, 255, 255, 210))
    # title lines
    f_title = font(SERIF_B, max(28, w // 10))
    lines = textwrap.wrap(title, width=6) or [title]
    y = h * 0.22
    for ln in lines[:3]:
        d.text((w*0.1, y), ln, font=f_title, fill=(255, 250, 240, 255))
        # measure height
        bb = d.textbbox((0, 0), ln, font=f_title)
        y += (bb[3] - bb[1]) + h * 0.02
    # accent rule
    d.rectangle([w*0.1, y + h*0.02, w*0.1 + w*0.16, y + h*0.02 + max(3, h // 160)], fill=accent + (255,))
    f_auth = font(SANS_R, max(16, w // 26))
    d.text((w*0.1, h*0.82), author, font=f_auth, fill=(255, 255, 255, 225))
    # leaf glyph
    cx, cy, sc = w*0.78, h*0.78, w*0.0024
    pts = []
    def cub(p0,p1,p2,p3,n=36):
        out=[]
        for i in range(1,n+1):
            t=i/n; u=1-t
            out.append((u**3*p0[0]+3*u*u*t*p1[0]+3*u*t*t*p2[0]+t**3*p3[0],
                        u**3*p0[1]+3*u*u*t*p1[1]+3*u*t*t*p2[1]+t**3*p3[1]))
        return out
    poly=[(4,20)] + cub((4,20),(4,8.5),(11,4),(21,4)) + cub((21,4),(21,14),(15,21),(4,20))
    poly=[(cx+(x-12.5)*sc, cy+(y-12)*sc) for x,y in poly]
    d.polygon(poly, fill=(255, 250, 240, 235))
    d.line([(cx+(4.6-12.5)*sc, cy+(19.6-12)*sc), (cx+(16-12.5)*sc, cy+(9-12)*sc)], fill=c_top+(255,), width=max(2, w//150))
    return img.convert('RGB')

def png_bytes(img):
    b = io.BytesIO(); img.save(b, 'PNG'); return b.getvalue()

# ---------------------------------------------------------------- cover
cover = cover_image(900, 1320, '山海拾叶', '林砚 著', (0x37, 0x82, 0x66), (0x17, 0x3B, 0x30))
cover_bytes = png_bytes(cover)

# ---------------------------------------------------------------- EPUB
chapters = [
("第一章 清晨的咖啡馆", "ch1.xhtml", """
<h1 id="ch1">第一章 清晨的咖啡馆</h1>
<p>七点一刻，街角那家咖啡馆刚刚把木门推开。风从门口灌进来，带着一点潮湿的纸页味道。许知遥把围巾往上拉了拉，在靠窗的位置坐下，从帆布包里取出一本边角磨损的旧书。</p>
<p>她习惯在一天真正开始之前读上几页。不是为了记住什么，只是让那些安静下来的句子，替她挡一挡外面匆忙的世界。</p>
<blockquote><p>“人总要在某个清晨，重新学会慢下来。”</p></blockquote>
<p>吧台后面的蒸汽升起来，在玻璃上凝成一层薄薄的雾。她伸出手指，在雾上画了一片叶子，叶脉很细，像是随时会被阳光抹去。</p>
<h2 id="sec11">清晨的仪式</h2>
<p>第一口咖啡总是烫的。<em>她并不着急</em>，只是把杯子捧在掌心，感受温度一点点渗进来。窗外的公交缓缓驶过，站牌下有人低头看表，有人抬头看天。</p>
<ul>
<li>读三页书，不必更多；</li>
<li>写下一句今天想记住的话；</li>
<li>在出门之前，对自己的影子点一点头。</li>
</ul>
"""),
("第二章 林间小路", "ch2.xhtml", """
<h1 id="ch2">第二章 林间小路</h1>
<p>周末的午后，她沿着城北的小路一直往山上走。两旁的树把天空剪成细碎的蓝色碎片，风一过，光影便在石阶上流动。</p>
<p>路并不陡，只是很长。走到半山腰的时候，她在一块被晒得温热的石头上坐下，翻开了随身带着的笔记本。</p>
<center><img src="images/forest.png" alt="林间小路"/></center>
<p>画面是朋友去年秋天画的：一条浅褐色的路，穿过层层叠叠的绿，尽头处有一小块明亮的天。她每次看见它，都能想起那天松针落在地上的声音。</p>
<blockquote><p>“枝叶把光筛了一遍，留给行人的，都是柔和的部分。”</p></blockquote>
<h2 id="sec21">写给未来的便条</h2>
<p>她在笔记本上写下几行字，字迹因为石阶上的风而略显歪斜：</p>
<pre><code>如果有一天走累了，
就找个有树荫的地方坐下来。
书页会替你记住页码，
路也会记得你走过。</code></pre>
<p>继续往上走，雾气渐渐浓了。她在岔路口看见一块手写的木牌，箭头指向更深处的竹林。于是她转了个弯，想看看那里究竟有什么。</p>
"""),
("第三章 旧书店的阁楼", "ch3.xhtml", """
<h1 id="ch3">第三章 旧书店的阁楼</h1>
<p>雨下得突然。许知遥躲进一条窄巷，推开了一扇挂着风铃的木门。门后是一家旧书店，书架高得需要梯子才能够到顶。</p>
<p>店主是个戴圆框眼镜的老人，正在给一摞发黄的杂志包上书皮。他朝楼上努了努嘴：“阁楼里还有一些旧版小说，随便看。”</p>
<h2 id="sec31">纸页之间的时间</h2>
<p>阁楼很矮，天窗开着一条缝，雨点落在玻璃上，声音细密而均匀。她蹲下来，抽出一本封面褪色的诗集，扉页上有一行钢笔字：</p>
<blockquote><p>“赠给阿禾，愿你走过的每一条路，都有花香。”</p></blockquote>
<p>她把书放回去，又抽出旁边的一本。里面夹着一张旧车票，日期已经模糊。她忽然想到，每一本被反复读过的书，都像一间小小的房子，住过不同时刻的人。</p>
<p>老人端着一壶热茶上来，笑着说：“喜欢的话，可以带去窗边看。书不怕被读旧，就怕一直没人翻。”</p>
<p>雨停的时候，天窗透下一束斜斜的光，把飘浮的灰尘照得清清楚楚。她合上书，听见风铃在楼下轻轻响了一声。</p>
"""),
("第四章 湖边的灯", "ch4.xhtml", """
<h1 id="ch4">第四章 湖边的灯</h1>
<p>傍晚，她坐车去了城外的湖边。湖面很平，远处的山像被墨水轻轻描过。岸边的长椅上落着几片叶子，她拂了拂，坐下来等天色暗下去。</p>
<p>这是她这个月第二次来这里。上一次是月初，湖上起了雾，什么也看不清，只听见水拍着岸边的石头。</p>
<h2 id="sec41">黄昏之后</h2>
<p>灯是在七点整亮起来的。先是对岸的一盏，然后是沿湖的一排，像有人沿着湖岸慢慢点亮一串温黄的珠子。她忽然觉得，阅读和这些灯很像——你不知道哪一盏会照亮哪一段路，但天黑了，它们总是会在那里。</p>
<p>她从包里拿出那本旧书，借着最后一点天光读完了最后一章。合上书的时候，远山只剩下一道深色的轮廓。她把书签夹回去，起身往回走。</p>
<blockquote><p>“夜色并不是终点，它只是让灯更有意义。”</p></blockquote>
<p>回程的车很空。她靠着窗，看湖边的灯一点点退远，变成几个模糊的金色光点，最后融进夜色里。</p>
"""),
]

forest = cover_image(900, 520, '林间小路', '插图 · 秋日', (0x4b, 0x7f, 0x66), (0x1d, 0x3b, 0x35), accent=(255, 232, 170))

def xhtml(title, body, css=True):
    return f'''<?xml version="1.0" encoding="utf-8"?>
<!DOCTYPE html>
<html xmlns="http://www.w3.org/1999/xhtml" xmlns:epub="http://www.idpf.org/2007/ops" xml:lang="zh-CN" lang="zh-CN">
<head><meta charset="utf-8"/><title>{title}</title>{'<link rel="stylesheet" type="text/css" href="style.css"/>' if css else ''}</head>
<body>
{body}
</body>
</html>
'''

nav = '''<?xml version="1.0" encoding="utf-8"?>
<html xmlns="http://www.w3.org/1999/xhtml" xmlns:epub="http://www.idpf.org/2007/ops" lang="zh-CN">
<head><meta charset="utf-8"/><title>目录</title></head>
<body>
<nav epub:type="toc" id="toc">
<h1>目录</h1>
<ol>
<li><a href="ch1.xhtml">第一章 清晨的咖啡馆</a>
  <ol><li><a href="ch1.xhtml#sec11">清晨的仪式</a></li></ol>
</li>
<li><a href="ch2.xhtml">第二章 林间小路</a>
  <ol><li><a href="ch2.xhtml#sec21">写给未来的便条</a></li></ol>
</li>
<li><a href="ch3.xhtml">第三章 旧书店的阁楼</a>
  <ol><li><a href="ch3.xhtml#sec31">纸页之间的时间</a></li></ol>
</li>
<li><a href="ch4.xhtml">第四章 湖边的灯</a>
  <ol><li><a href="ch4.xhtml#sec41">黄昏之后</a></li></ol>
</li>
</ol>
</nav>
</body>
</html>
'''

opf = '''<?xml version="1.0" encoding="utf-8"?>
<package xmlns="http://www.idpf.org/2007/opf" version="3.0" unique-identifier="bookid" xml:lang="zh-CN">
  <metadata xmlns:dc="http://purl.org/dc/elements/1.1/">
    <dc:identifier id="bookid">urn:uuid:leafread-demo-0001</dc:identifier>
    <dc:title>山海拾叶</dc:title>
    <dc:creator>林砚</dc:creator>
    <dc:language>zh-CN</dc:language>
    <dc:publisher>拾叶文库</dc:publisher>
    <dc:description>一部关于慢读、行走与旧书店的短篇集：从清晨的咖啡馆出发，穿过林间小路，在旧书店的阁楼里躲雨，最后在湖边看灯亮起。</dc:description>
    <meta property="dcterms:modified">2026-12-20T08:00:00Z</meta>
    <meta name="cover" content="cover-img"/>
  </metadata>
  <manifest>
    <item id="nav" href="nav.xhtml" media-type="application/xhtml+xml" properties="nav"/>
    <item id="css" href="style.css" media-type="text/css"/>
    <item id="cover-img" href="images/cover.png" media-type="image/png" properties="cover-image"/>
    <item id="forest-img" href="images/forest.png" media-type="image/png"/>
    <item id="ch1" href="ch1.xhtml" media-type="application/xhtml+xml"/>
    <item id="ch2" href="ch2.xhtml" media-type="application/xhtml+xml"/>
    <item id="ch3" href="ch3.xhtml" media-type="application/xhtml+xml"/>
    <item id="ch4" href="ch4.xhtml" media-type="application/xhtml+xml"/>
  </manifest>
  <spine>
    <itemref idref="ch1"/>
    <itemref idref="ch2"/>
    <itemref idref="ch3"/>
    <itemref idref="ch4"/>
  </spine>
</package>
'''

container = '''<?xml version="1.0" encoding="utf-8"?>
<container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container">
  <rootfiles><rootfile full-path="OEBPS/content.opf" media-type="application/oebps-package+xml"/></rootfiles>
</container>
'''
css = '''body { font-family: serif; line-height: 1.8; }
h1 { font-size: 1.6em; }
blockquote { border-left: 3px solid #2f6f57; padding-left: 1em; color: #555; }
pre { background: #f4f6f5; padding: 0.8em; border-radius: 6px; }
'''

epub_path = os.path.join(OUT, '山海拾叶.epub')
with zipfile.ZipFile(epub_path, 'w') as z:
    zi = zipfile.ZipInfo('mimetype', date_time=(2026, 1, 1, 0, 0, 0))
    zi.compress_type = zipfile.ZIP_STORED
    z.writestr(zi, 'application/epub+zip')
    def add(name, data, comp=zipfile.ZIP_DEFLATED):
        if isinstance(data, str): data = data.encode('utf-8')
        z.writestr(name, data, compress_type=comp)
    add('META-INF/container.xml', container)
    add('OEBPS/content.opf', opf)
    add('OEBPS/nav.xhtml', nav)
    add('OEBPS/style.css', css)
    add('OEBPS/images/cover.png', cover_bytes)
    add('OEBPS/images/forest.png', png_bytes(forest))
    for title, fn, body in chapters:
        add('OEBPS/' + fn, xhtml(title, body))

# ---------------------------------------------------------------- TXT
para = "窗外的雨还没有停。她把书翻到折角的那一页，手指沿着字行慢慢移动，像是在确认一条熟悉的小路仍然通向原来的地方。桌上的茶已经凉了，杯壁上凝着细小的水珠，窗玻璃上映出房间里那盏台灯的暖黄色光。"
txt = f"""星海拾遗
沈知白

第一章 夜航船

{para}
{para}

{para}

第二章 灯塔与信

{para}

“如果你收到这封信，说明潮水已经退了。”她轻声念出信纸上的第一句话，然后把纸折好，放回抽屉最里面。
{para}

第三章 归途

{para}
{para}
"""
# small body with real paragraphs
with open(os.path.join(OUT, '星海拾遗.txt'), 'w', encoding='utf-8') as f:
    f.write(txt)

# ---------------------------------------------------------------- Markdown
md = '''---
title: 阅读设计笔记
author: 拾叶编辑部
---

# 阅读设计笔记

好的阅读器应当像一张干净的书桌：不抢注意力，却把需要的东西都放在手边。

## 页面与留白

- **字号**：正文 18–21 之间最舒适，长文阅读时可以随时微调。
- **行距**：中文正文推荐 1.6–1.8 倍行距，段落之间留一点呼吸。
- **页边距**：留白不是浪费，而是让视线可以停下来。

> 阅读不是把文字塞进眼睛，而是给思绪留出回声的空间。

## 排版细节

段落首行不必强制缩进，段间距已经足够区分层次。引用使用左侧细线标记，代码块使用浅色底板：

```c
typedef struct Reader {
    int chapter;
    uint32_t off;
} Reader;
```

行内代码如 `Ctrl+F` 可以搜索全书，`Ctrl+D` 可以添加书签。列表也可以嵌套：

1. 打开一本书
   - EPUB / TXT / Markdown
   - HTML / FB2 / CBZ
2. 调整字号与页边距
3. 拖选文字添加高亮与笔记

### 小提示

*斜体* 用来强调语气，**粗体** 用来标记重点，~~删除线~~ 保留修改的痕迹。你可以访问 [项目主页](https://example.com/leafread) 了解更多（示例链接）。

---

最后记住：工具越安静，书里的声音就越清楚。
'''
with open(os.path.join(OUT, '阅读设计笔记.md'), 'w', encoding='utf-8') as f:
    f.write(md)

# ---------------------------------------------------------------- HTML
html = '''<!DOCTYPE html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<title>一片叶子的旅行</title>
<style>body { font-family: serif; }</style>
</head>
<body>
<article>
<h1>一片叶子的旅行</h1>
<p class="lead">春天的时候，它还只是枝头一点嫩绿；到了夏天，雨水把它洗得发亮；等到秋风起，它松开手，开始一场不着急的旅行。</p>
<h2>从枝头出发</h2>
<p>它先落在一位老人的肩上。老人正在公园的长椅上看报纸，没有察觉。过了一会儿，风又把它带起来，越过草地，落在一条小路上。</p>
<ul>
<li>它经过清晨的露水；</li>
<li>经过孩子的风筝线；</li>
<li>经过一只在墙头打盹的猫。</li>
</ul>
<blockquote>“叶子从不问自己要去哪里，它只是把每一阵风都当作新的方向。”</blockquote>
<h2>落在书页之间</h2>
<p>傍晚的时候，一个女孩在长椅上读书。风把叶子吹到她摊开的书页上，她低头看了很久，然后小心地把它夹进书里，合上书，起身回家。</p>
<p><img src="images/leaf.png" alt="一片叶子"/></p>
<hr/>
<p>许多年以后，她再次翻开那本书，叶子已经变得很薄、很脆，却依然保留着当年的颜色。</p>
<p><a href="https://example.com/leaf">了解更多关于这本小书的故事</a></p>
</article>
</body>
</html>
'''
if os.path.exists('samples/images'):
    pass
os.makedirs(os.path.join(OUT, 'images'), exist_ok=True)
leaf_img = cover_image(800, 500, '一片叶子', '插图 · 示例', (0x6b, 0x8f, 0x5a), (0x2a, 0x44, 0x31), accent=(255, 230, 160))
leaf_img.save(os.path.join(OUT, 'images', 'leaf.png'))
with open(os.path.join(OUT, '一片叶子的旅行.html'), 'w', encoding='utf-8') as f:
    f.write(html)

# ---------------------------------------------------------------- FB2
fb2_cover = cover_image(700, 1000, '月下短歌', '苏晚 著', (0x3d, 0x46, 0x78), (0x18, 0x1c, 0x36), accent=(255, 220, 170))
fb2_bytes = png_bytes(fb2_cover)
fb2 = f'''<?xml version="1.0" encoding="utf-8"?>
<FictionBook xmlns="http://www.gribuser.ru/xml/fictionbook/2.0" xmlns:l="http://www.w3.org/1999/xlink">
<description>
  <title-info>
    <genre>poetry</genre>
    <author><first-name>苏</first-name><last-name>晚</last-name></author>
    <book-title>月下短歌</book-title>
    <annotation><p>收录三首关于夜晚、月光与归途的短章。</p></annotation>
    <lang>zh-CN</lang>
    <coverpage><image l:href="#cover.png"/></coverpage>
  </title-info>
  <document-info><version>1.0</version></document-info>
</description>
<body>
  <title><p>月下短歌</p></title>
  <epigraph><p>愿每一条夜路，都有一盏灯在等你。</p></epigraph>
  <section>
    <title><p>一、夜行</p></title>
    <p>月亮从屋脊后面升起来，像一封没有署名的信，被轻轻放在夜的窗台上。</p>
    <p>我沿着河堤走，听见水声把白天说过的话一遍遍洗淡。<emphasis>远处的桥灯连成一条虚线</emphasis>，仿佛可以沿着它，走到很久以前。</p>
    <empty-line/>
    <p>风吹过芦苇的时候，整条河都弯了一下腰。</p>
  </section>
  <section>
    <title><p>二、窗前的灯</p></title>
    <p>对面楼上有一扇窗总是亮到很晚。有时是一个人在读书，有时只是忘了关灯。</p>
    <p>我猜那些灯光也在互相阅读——隔着夜色，<strong>安静地确认彼此都还醒着</strong>。</p>
    <empty-line/>
    <p>后来那盏灯灭了。我才发现，自己已经对着它站了很久。</p>
  </section>
  <section>
    <title><p>三、归途</p></title>
    <p>末班车很空，司机把广播调得很轻。车窗上蒙着一层水汽，我用指尖画了一片叶子。</p>
    <p>到站的时候，雨刚好停了。路灯照在湿漉漉的地面上，像把整条街都翻到了发光的那一页。</p>
    <empty-line/>
    <p>我收起伞，往家的方向走。楼上那扇窗亮着灯。</p>
  </section>
</body>
<binary id="cover.png" content-type="image/png">{base64.b64encode(fb2_bytes).decode('ascii')}</binary>
</FictionBook>
'''
with open(os.path.join(OUT, '月下短歌.fb2'), 'w', encoding='utf-8') as f:
    f.write(fb2)

# ---------------------------------------------------------------- CBZ
def comic_page(idx, title, text, c1, c2):
    img = Image.new('RGB', (1000, 1400), (245, 242, 234))
    d = ImageDraw.Draw(img)
    d.rounded_rectangle([0, 0, 999, 1399], radius=0, fill=(250, 248, 242))
    d.rectangle([40, 40, 960, 1360], outline=(30, 34, 32), width=6)
    if idx == 1:
        # cover page
        bg = cover_image(1000, 1400, title, '小满 编绘', c1, c2, accent=(255, 214, 140))
        return bg
    # panels
    f_title = font(SANS_B, 44)
    f_text = font(SANS_R, 30)
    d.text((70, 70), title, font=f_title, fill=(30, 34, 32))
    d.line([(70, 135), (930, 135)], fill=(30, 34, 32), width=4)
    # large panel
    d.rectangle([70, 170, 930, 920], fill=(226, 236, 226), outline=(30, 34, 32), width=4)
    # simple landscape inside panel
    d.ellipse([650, 230, 800, 380], fill=(255, 220, 150), outline=(30, 34, 32), width=4)
    d.polygon([(70, 800), (320, 470), (560, 760), (740, 560), (930, 800), (930, 920), (70, 920)], fill=(92, 140, 112))
    d.polygon([(70, 860), (360, 660), (640, 880), (930, 700), (930, 920), (70, 920)], fill=(60, 102, 84))
    # text box
    d.rectangle([70, 960, 930, 1320], fill=(255, 255, 255), outline=(30, 34, 32), width=4)
    # wrap text
    lines = []
    cur = ''
    for ch in text:
        cur += ch
        if len(cur) >= 22:
            lines.append(cur); cur = ''
    if cur: lines.append(cur)
    y = 985
    for ln in lines[:7]:
        d.text((95, y), ln, font=f_text, fill=(35, 38, 36))
        y += 44
    return img

pages = [
    ("第一话 清晨的邮差", "清晨六点，邮差阿树推着自行车出门。今天的风很轻，像刚晒过的被单，带着一点太阳的味道。", (0x4d, 0x86, 0x72), (0x1e, 0x3f, 0x36)),
    ("第二话 河边的信", "他在石桥边停下，发现邮包最底下压着一封没有地址的信。信封上只画了一片叶子，和一行小字：交给春天。", (0x5c, 0x7f, 0x9e), (0x23, 0x35, 0x4c)),
    ("第三话 找到收信人", "阿树沿着河一直走。柳条垂到水面，孩子们在放风筝。他问了很多人，最后在旧书店门口，看见一个正在晒书的女孩。", (0x8a, 0x7a, 0x55), (0x3f, 0x32, 0x24)),
    ("第四话 春天的回信", "女孩接过信，笑着拆开。里面是一片压平的叶子。她说，谢谢你，这就是春天寄来的回信。", (0x7a, 0x6b, 0x93), (0x35, 0x2c, 0x4a)),
]
cbz_path = os.path.join(OUT, '清晨的邮差.cbz')
with zipfile.ZipFile(cbz_path, 'w', zipfile.ZIP_DEFLATED) as z:
    info = '''<?xml version="1.0" encoding="utf-8"?>
<ComicInfo xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" xmlns:xsd="http://www.w3.org/2001/XMLSchema">
  <Title>清晨的邮差</Title>
  <Writer>小满</Writer>
  <Summary>邮差阿树在一个清晨，送出一封没有地址的信。</Summary>
</ComicInfo>'''
    z.writestr('ComicInfo.xml', info.encode('utf-8'))
    for i, (t, txt, c1, c2) in enumerate(pages, 1):
        img = comic_page(i, t, txt, c1, c2)
        buf = io.BytesIO(); img.save(buf, 'PNG')
        z.writestr(f'pages/{i:02d}.png', buf.getvalue())

print('samples written:')
for fn in sorted(os.listdir(OUT)):
    p = os.path.join(OUT, fn)
    if os.path.isfile(p): print(' ', fn, os.path.getsize(p))
