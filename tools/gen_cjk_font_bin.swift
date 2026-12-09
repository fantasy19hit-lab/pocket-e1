#!/usr/bin/env swift
// Generates a compact binary 24px anti-aliased CJK font pack covering all GB2312 Level-1 + Level-2
// Hanzi + common punctuation & local music/story chars (~7,900 glyphs) using an OFL-licensed
// open-source CJK font (--font /path/to/NotoSansCJKsc-Bold.otf or E1_OFL_FONT).
import Foundation
import CoreGraphics
import CoreText

let scriptURL = URL(fileURLWithPath: #filePath,
                    relativeTo: URL(fileURLWithPath: FileManager.default.currentDirectoryPath)).standardizedFileURL
let outPath = scriptURL.deletingLastPathComponent().deletingLastPathComponent().appendingPathComponent("assets/font_cjk24.bin").path

// Collect ALL GB2312 Level-1 + Level-2 Hanzi (zones 0xB0..0xF7 -> 6,763 chars)
// + symbols (0xA1..0xA9) + CJK punctuation/brackets + fullwidth ASCII + Kana + story/music extras
// so local song titles, artist names, album names, and stories NEVER show missing blank glyphs!
var cpSet = Set<UInt32>()

// ASCII printable + common Latin-1 & dashes/quotes
for c in UInt32(0x20)...UInt32(0x7E) { cpSet.insert(c) }
for c in [UInt32(0x00B7), 0x2014, 0x2018, 0x2019, 0x201C, 0x201D, 0x2026, 0x2605, 0x2606, 0x266A, 0x266B] { cpSet.insert(c) }
// CJK punctuation (「」『』【】《》、。), Hiragana & Katakana, Fullwidth ASCII (（），！？：～)
for c in UInt32(0x3000)...UInt32(0x30FF) { cpSet.insert(c) }
for c in UInt32(0xFF01)...UInt32(0xFF5E) { cpSet.insert(c) }

// Decode GB18030 / GB2312 symbols (0xA1..0xA9) + Level-1 (0xB0..0xD7) + Level-2 (0xD8..0xF7)
let gbEnc = String.Encoding(rawValue: CFStringConvertEncodingToNSStringEncoding(
    CFStringEncoding(CFStringEncodings.GB_18030_2000.rawValue)))

for hi in 0xA1...0xA9 {
    for lo in 0xA1...0xFE {
        let bytes: [UInt8] = [UInt8(hi), UInt8(lo)]
        if let s = String(bytes: bytes, encoding: gbEnc), s.unicodeScalars.count == 1 {
            cpSet.insert(s.unicodeScalars.first!.value)
        }
    }
}
for hi in 0xB0...0xF7 {
    for lo in 0xA1...0xFE {
        if hi == 0xD7 && lo >= 0xFA { continue }
        let bytes: [UInt8] = [UInt8(hi), UInt8(lo)]
        if let s = String(bytes: bytes, encoding: gbEnc), s.unicodeScalars.count == 1 {
            cpSet.insert(s.unicodeScalars.first!.value)
        }
    }
}
// Extra rare Hanzi & Traditional characters frequently used in Chinese song / band / singer titles
let extras = "喆炫飒拽囧萌懵琦琪曦璨薇潇岚轩霏嫣缈琥珀栀萬能旅店樂團愛夢風雲雨雪花月星海山河湖江林森野草木葉秋夏冬春晨暮曉夜歌聲詞曲調韻舞影光輝耀閃爍燦爛晴陰霧霜露冰焰燃燒灰燼寂寞孤獨憂鬱快樂幸福甜蜜溫柔浪漫記憶回憶曾經永遠瞬間錯覺真實虛幻秘密謎團偵探冒險勇氣奇蹟魔法精靈龍鳳虎豹狼狐熊貓兔鹿鳥魚鯨鯊蝶蜂蟻蟬蛙龜蛇馬牛羊豬狗雞鴨鵝呦哟嗯哦啊哇呀嘛呢吧啦呗咯咧哒嘀咚叮铛锵铿咚锵哒啦囉喔唉咦嗨嘿哈嘻呵哼呣唔噢喲喵汪咩哞嘎呱咕叽喳啾嗡嘶嗖砰嘭啪咔嚓嗒噠咣哐啷噹鏘錚鏗噗哧唰刷嘩啦淅瀝轟隆咕嚕咕嘟噗通噔咯呐吶唄嘞喽嘍啰囉哪喂唉哎诶欸呸啐嘘噓嗬吼叫喊唱念讀說講談聊問答聽聞看望見觀賞覓尋探索發現尋找追逐奔跑飛翔跳躍翻滾旋轉搖擺晃動閃躲藏匿追蹤捕獲拯救守護保護戰鬥勝利失敗英雄王者公主王子騎士魔法師女巫惡龍怪獸妖怪天使惡魔幽靈殭屍骷髏吸血鬼外星人機器人恐龍霸王龍企鵝海豚水母章魚螃蟹珍珠寶石鑽石黃金白銀青銅黑曜石紅石綠寶石青金石螢石岩漿瀑布溪流湖泊海洋沙漠草原雪原冰原火山島嶼洞穴城堡宮殿村莊城市森林花園農場動物園遊樂園圖書館博物館科學館宇宙星球銀河太陽月亮地球火星木星土星彗星流星隕石黑洞彩虹極光閃電雷鳴颱風地震日出日落黃昏黎明午夜清晨傍晚深夜四季週末假日生日節日春節清明端午七夕中秋重陽冬至聖誕新年快樂萬事如意心想事成健康成長學習進步聰明伶俐活潑可愛勇敢堅強善良誠實謙虛禮貌團結友愛感恩珍惜努力堅持夢想成真未來可期傳奇獨一無二歲月青春時代回憶錄現場版純音樂伴奏無損經典懷舊搖滾民謠爵士電子說唱嘻哈國風古風兒歌童謠晚安故事繪本"
for sc in extras.unicodeScalars { cpSet.insert(sc.value) }

let cps = cpSet.sorted()
print("Rasterizing \(cps.count) CJK+ASCII glyphs at 24px...")

func resolveOflFontPath() -> String {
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
let oflPath = resolveOflFontPath()
guard let oflDescs = CTFontManagerCreateFontDescriptorsFromURL(URL(fileURLWithPath: oflPath) as CFURL) as? [CTFontDescriptor],
      let oflDesc = oflDescs.first else {
    fputs("Error: Could not load font from \(oflPath)\n", stderr)
    exit(1)
}
let fontSize: CGFloat = 22.0
let boxH = 24
let font = CTFontCreateWithFontDescriptor(oflDesc, fontSize, nil)
let cs = CGColorSpaceCreateDeviceGray()

struct Entry {
    var cp: UInt32
    var w: UInt8
    var h: UInt8
    var adv: UInt8
    var pad: UInt8
    var offset: UInt32
}

var entries: [Entry] = []
var blob = Data()
entries.reserveCapacity(cps.count)

let whiteCG = CGColor(colorSpace: cs, components: [1.0, 1.0])!

for cp in cps {
    let str = String(UnicodeScalar(cp)!)
    let attr: [CFString: Any] = [
        kCTFontAttributeName: font,
        kCTForegroundColorAttributeName: whiteCG,
        kCTForegroundColorFromContextAttributeName: true
    ]
    let astr = CFAttributedStringCreate(kCFAllocatorDefault, str as CFString, attr as CFDictionary)!
    let line = CTLineCreateWithAttributedString(astr)
    let typW = ceil(CTLineGetTypographicBounds(line, nil, nil, nil))
    let w = max(4, min(28, Int(typW) + 1))
    let adv = max(4, min(28, Int(typW)))

    var pixels = [UInt8](repeating: 0, count: w * boxH)
    pixels.withUnsafeMutableBytes { raw in
        if let ctx = CGContext(data: raw.baseAddress, width: w, height: boxH,
                               bitsPerComponent: 8, bytesPerRow: w,
                               space: cs, bitmapInfo: 0) {
            ctx.setFillColor(gray: 0.0, alpha: 1.0)
            ctx.fill(CGRect(x: 0, y: 0, width: w, height: boxH))
            ctx.setFillColor(gray: 1.0, alpha: 1.0)
            ctx.setShouldAntialias(true)
            ctx.setAllowsFontSmoothing(false)
            ctx.textPosition = CGPoint(x: 0.5, y: 4.5)
            CTLineDraw(line, ctx)
        }
    }

    // CGContext memory buffer is already top-down (y=0 in CoreGraphics maps to row boxH-1 in memory),
    // so append `pixels` directly without flipping!
    let off = UInt32(blob.count)
    blob.append(contentsOf: pixels)
    entries.append(Entry(cp: cp, w: UInt8(w), h: UInt8(boxH), adv: UInt8(adv), pad: 0, offset: off))
}

var out = Data()
func appendU32(_ v: UInt32) {
    var le = v.littleEndian
    withUnsafeBytes(of: &le) { out.append(contentsOf: $0) }
}
appendU32(0x3146434D) // "MCF1"
appendU32(UInt32(entries.count))
appendU32(UInt32(blob.count))
for e in entries {
    appendU32(e.cp)
    out.append(e.w)
    out.append(e.h)
    out.append(e.adv)
    out.append(e.pad)
    appendU32(e.offset)
}
out.append(blob)
try out.write(to: URL(fileURLWithPath: outPath))
print("Wrote \(outPath): \(entries.count) glyphs, \(out.count) bytes (\(String(format: "%.2f", Double(out.count)/1048576.0)) MB)")
