import CoreGraphics
import CoreText
import Foundation

// Bake crisp 24px, 28px, and 36px anti-aliased Chinese + ASCII bitmap fonts into C header.
// Tuned for Sogou E1 1.54-inch 320x320 screen (~27.6mm physical) & young-reader clarity.
// Uses an OFL-licensed open-source CJK font (e.g. Noto Sans CJK SC Bold) supplied via
// --font <path> or E1_OFL_FONT environment variable — never redistributes proprietary OS fonts.
let baseChars = """
 !"#$%&'()*+,-./0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_`abcdefghijklmnopqrstuvwxyz{|}~
声波雷达精灵蛋工坊生物图鉴伙伴哨兵红绿灯开始捕获捉迷藏潜行模式返回主页设置静音音量电量满格中低
按住说话松开听回答正在倾听思考中连接云端未连网络离线可用回家连即可召唤按捕获键录秒现实声音孵出你的专属
已解锁未发现声源方向强弱静音安全警戒发现动静快藏好叫一声听原声问伙伴切回原厂呼吸灯振动开启关闭
前左右后左上右上左下右下点击继续再抓一只收集进度编号时间确认取消长按电源关机
轻点我在听想一想我来说没连网连接中按录抓声音听叫声长按回原厂开关闭爸爸妈妈
，。！？：；、（）【】·…—+-×%°★☆
义卧定房描绪茉莉证误错
七万三不与丛东两个串为举之乌乐乘九也习书了事二于互五交亮亲人仅今他以仪们份企休优会伞伯但位体侦侧便信倍假做停像儿元充先光克兔入八公六共典兽内冒军冠冬冰冻净准减凑几凯刀刃分划删利别到刷券刺剑剩剪力功加勇勒勺包化区医十千升午华单博卜占卡印卷厅历厚去又叉友双受变口古叭叮台史叶吃合吉吊同吐吧吹吼呀呜呢呱呵和咔咕咚咩咪咬咯品哄哈响哎哒哞哥哦哭哼唇唧唱啃啄啊啦啪啵喂喇喉喊喔喜喝喵喷嗒嗡嗯嗵嘀嘘嘟嘴嘶噜器噪噼嚓四团围圆圈土圣地场坐块坚坪垫城域基堂堆堡塔塘填境士壮壳壶备复外多夜够大天太夫失头奏奔奖女奶姆威嫩子字存学它宇完宙宝宠客室宽密察对小少尔尖尚就尽尾局屋展山岛岩川州巨差巴巾币市布帆帮常帽幕干平并幽广庄床序底廊建弟张弯弹当彩影很律得御循微德心必态怕怪恐恢恩惊感愿戏成或截户扁手才扑打托扣扩扫扬找把投护抱拉拍拔拜拟拦拼持挂挡挤捡换掉掌排探控推搜搭携摇摘摸播撼攒支攻放故敢散数敲文斑料断斯新旁旅旋无日早明星春是昼晒晚晨普晰晶暂暖曲更曼最月有朋服期木本朵杂杆材村条杯杰极林枚果架柔柿标树样核根案桌桑梦梯械棉棒棚森棵椰楼橘橡次欢欧歇歌步歪母每比毛毯民气水求池汪汽沉沙河治法泡泼洋洪活派流浑浪浮海润淡深添清渴游溪滋滑滴漂漆演漫潮火灰炽烛烤烧热焰然照熊燃爆爬爱爽片牌牙牛牧特狐狗狸狼猪猫猴王玩环珊球琴瑚瑞瓜瓶甜田由甲画留病登白百皇皮盒盖目直相盾看真眼着睛睡石矿码破础硬碟磕礼神福禾种科秘积移稳穹空窗站章童竹笋笑笔符第笼等筏筒筝管箭箱篇篝粉糕糖索紫累级纯纹组织经绘给绳维绵综缺羊美羽翅翻翼老者耍耳耶聊聪肚肤肥背胖胜胸能脆脑脖脚膀自舌舒舞船色艺艾节花芽苏苔若英苹范草荐荒荧荷莓菜萌萝营落蓝蔫蔬虎虫蚁蚂蚪蛇蛙蛛蜂蜘蜜蜡蝌蝙蝠蝴蝶螃蟹血衣补表袋被裂装裤西要观规视觉角计讲许识词试诗语请读课谁谜谣谧谷豚象豪贝败货赚赛赢赤走起超足跃跑跟路跳踢踪蹦身躲车转轮轰载辑输边过迈迎近还退选通速造道遮部都配酱酸醒采里重金针钓钢钮钵钻铁铃银链铿锵镲门闪阁阔防阳阵阶阿附际降限除险陪随隙雕雨雪零震霍露霸青靠面韦顶顺顿颂领频颗题颜风飘飞食餐饭饱首香马骑骨高魔鱼鲜鲨鲸鸟鸡鸣鹅鹉鹦麦黄黑鼓鼠鼻齐齿龙龟
"""

var seen = Set<UInt32>()
var codepoints = [UInt32]()
for scalar in baseChars.unicodeScalars {
    let v = scalar.value
    if v >= 32 && !seen.contains(v) {
        seen.insert(v)
        codepoints.append(v)
    }
}
codepoints.sort()

// Load OFL open-source CJK font (e.g. NotoSansCJKsc-Bold.otf) from --font <path> or E1_OFL_FONT.
func resolveFontPath() -> String {
    let args = CommandLine.arguments
    if let idx = args.firstIndex(of: "--font"), idx + 1 < args.count {
        return args[idx + 1]
    }
    if let envPath = ProcessInfo.processInfo.environment["E1_OFL_FONT"], !envPath.isEmpty {
        return envPath
    }
    fputs("Error: Please supply an OFL-licensed CJK font via --font /path/to/NotoSansCJKsc-Bold.otf or E1_OFL_FONT.\n", stderr)
    exit(1)
}

let fontPath = resolveFontPath()
let fontURL = URL(fileURLWithPath: fontPath)
guard let descs = CTFontManagerCreateFontDescriptorsFromURL(fontURL as CFURL) as? [CTFontDescriptor],
      let baseDesc = descs.first else {
    fputs("Error: Could not load font descriptor from \(fontPath)\n", stderr)
    exit(1)
}
let loadedName = (CTFontDescriptorCopyAttribute(baseDesc, kCTFontNameAttribute) as? String) ?? fontURL.lastPathComponent
print("Using OFL font: \(loadedName) (\(fontPath))")

var fontCache = [CGFloat: CTFont]()
func makeFont(size: CGFloat) -> CTFont {
    if let cached = fontCache[size] { return cached }
    let f = CTFontCreateWithFontDescriptor(baseDesc, size, nil)
    fontCache[size] = f
    return f
}

func renderGlyph(_ cp: UInt32, size: Int) -> (adv: Int, w: Int, h: Int, data: [UInt8]) {
    let str = String(UnicodeScalar(cp)!)
    let isAscii = cp < 128
    let fontSize = CGFloat(size) * (isAscii ? 0.84 : 0.94)
    let ctFont = makeFont(size: fontSize)
    let attrs: [NSAttributedString.Key: Any] = [
        NSAttributedString.Key(kCTFontAttributeName as String): ctFont,
        NSAttributedString.Key(kCTForegroundColorAttributeName as String): CGColor(gray: 1.0, alpha: 1.0),
    ]
    let attrStr = NSAttributedString(string: str, attributes: attrs)
    let line = CTLineCreateWithAttributedString(attrStr)
    let bounds = CTLineGetBoundsWithOptions(line, .useOpticalBounds)
    let w = isAscii ? max(size * 55 / 100, Int(ceil(bounds.width)) + 3) : size
    let h = size
    var pixels = [UInt8](repeating: 0, count: w * h)
    let cs = CGColorSpaceCreateDeviceGray()
    guard let ctx = CGContext(
        data: &pixels, width: w, height: h, bitsPerComponent: 8, bytesPerRow: w,
        space: cs, bitmapInfo: CGImageAlphaInfo.none.rawValue
    ) else { return (w, w, h, pixels) }

    ctx.setFillColor(gray: 0.0, alpha: 1.0)
    ctx.fill(CGRect(x: 0, y: 0, width: w, height: h))
    ctx.setAllowsAntialiasing(true)
    ctx.setShouldSmoothFonts(false)

    let dx = max(0.0, (CGFloat(w) - bounds.width) / 2.0 - bounds.origin.x)
    // Vertically center optical bounds inside the cell
    let dy = (CGFloat(h) - bounds.height) / 2.0 - bounds.origin.y
    ctx.textPosition = CGPoint(x: dx, y: dy)
    CTLineDraw(line, ctx)

    let adv = isAscii ? (cp == 32 ? max(6, size / 3) : min(w, Int(ceil(bounds.width)) + 2)) : size
    return (max(5, adv), w, h, pixels)
}

let scriptURL = URL(fileURLWithPath: #filePath,
                    relativeTo: URL(fileURLWithPath: FileManager.default.currentDirectoryPath)).standardizedFileURL
let outPath = scriptURL.deletingLastPathComponent().deletingLastPathComponent().appendingPathComponent("src/mc_font.h").path
var out = [String]()
out.append("#ifndef MC_FONT_H")
out.append("#define MC_FONT_H")
out.append("#include <stdint.h>")
out.append("")
out.append("typedef struct {")
out.append("    uint32_t cp;")
out.append("    uint8_t adv, w, h;")
out.append("    uint32_t offset;")
out.append("} McGlyph;")
out.append("")

for sz in [24, 28, 36] {
    var blob = [UInt8]()
    var table = [String]()
    for cp in codepoints {
        let g = renderGlyph(cp, size: sz)
        let off = blob.count
        blob.append(contentsOf: g.data)
        table.append("  { \(cp)u, \(g.adv), \(g.w), \(g.h), \(off)u },")
    }
    out.append("#define MC_FONT\(sz)_COUNT \(codepoints.count)")
    out.append("static const McGlyph MC_FONT\(sz)_GLYPHS[MC_FONT\(sz)_COUNT] = {")
    out.append(contentsOf: table)
    out.append("};")
    out.append("static const uint8_t MC_FONT\(sz)_DATA[\(blob.count)] = {")
    var row = [String]()
    for (idx, b) in blob.enumerated() {
        row.append("\(b)")
        if row.count == 24 || idx == blob.count - 1 {
            out.append("  " + row.joined(separator: ",") + (idx == blob.count - 1 ? "" : ","))
            row.removeAll()
        }
    }
    out.append("};")
    out.append("")
}

out.append("#endif /* MC_FONT_H */")
try out.joined(separator: "\n").write(toFile: outPath, atomically: true, encoding: .utf8)
print("Baked \(codepoints.count) glyphs (24px, 28px & 36px) -> \(outPath)")
