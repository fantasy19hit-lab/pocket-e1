#define _POSIX_C_SOURCE 200809L
#include "mc_learn.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const McEngItem MC_ENG_ITEMS[MC_ENG_COUNT] = {
    /* Stage 0 (基础6音 + 7个基础拼读词 = 13项; 前4项固定热身 m -> a -> t -> mat) */
    { "m",   "m",     "嗯 · 妈妈", "v_eng_m.wav",     "a",   "t",   "m|em|嗯|妈|木",            0, false, 0 },
    { "a",   "a",     "哎 · 苹果", "v_eng_a.wav",     "m",   "t",   "a|ei|哎|阿|爱|苹果",       0, false, 2 },
    { "t",   "t",     "特 · 弹舌", "v_eng_t.wav",     "m",   "a",   "t|ti|特|踢",               0, false, 0 },
    { "mat", "m-a-t", "小地毯",    "v_eng_w_mat.wav", "at",  "sat", "mat|麦特|地毯|垫子",       0, true,  1 },
    { "s",   "s",     "嘶 · 小蛇", "v_eng_s.wav",     "m",   "p",   "s|es|嘶|蛇",               0, false, 0 },
    { "p",   "p",     "泼 · 吹气", "v_eng_p.wav",     "b",   "t",   "p|pi|泼|皮",               0, false, 0 },
    { "i",   "i",     "衣 · 坐下", "v_eng_i.wav",     "a",   "e",   "i|ai|衣|一",               0, false, 0 },
    { "at",  "a-t",   "拼读 at",   "v_eng_w_at.wav",  "mat", "sat", "at|艾特|阿特",             0, true,  0 },
    { "sat", "s-a-t", "坐下",      "v_eng_w_sat.wav", "mat", "at",  "sat|赛特|坐下",            0, true,  0 },
    { "pat", "p-a-t", "拍一拍",    "v_eng_w_pat.wav", "sat", "mat", "pat|派特|拍|拍一拍",       0, true,  0 },
    { "sit", "s-i-t", "坐下来",    "v_eng_w_sit.wav", "sat", "pin", "sit|西特|坐下来|坐",       0, true,  1 },
    { "pin", "p-i-n", "小别针",    "v_eng_w_pin.wav", "sit", "pat", "pin|拼|品|别针",           0, true,  0 },
    { "tap", "t-a-p", "水龙头",    "v_eng_w_tap.wav", "pat", "mat", "tap|太普|塔普|龙头|拍打",  0, true,  0 },

    /* Stage 1 (进阶音 c,n,d,o,g,b + 动物与自然 9词 = 15项) */
    { "c",   "c",     "磕 · 小猫", "v_eng_c.wav",     "s",   "o",   "c|si|磕|西",               1, false, 4 },
    { "n",   "n",     "恩 · 鼻音", "v_eng_n.wav",     "m",   "u",   "n|en|恩",                  1, false, 0 },
    { "d",   "d",     "得 · 小狗", "v_eng_d.wav",     "b",   "p",   "d|di|得|弟",               1, false, 5 },
    { "o",   "o",     "哦 · 圆口", "v_eng_o.wav",     "a",   "c",   "o|ou|哦|欧",               1, false, 0 },
    { "g",   "g",     "哥 · 喉音", "v_eng_g.wav",     "c",   "d",   "g|ji|哥|鸡",               1, false, 0 },
    { "b",   "b",     "啵 · 双唇", "v_eng_b.wav",     "d",   "p",   "b|bi|啵|波",               1, false, 0 },
    { "cat", "c-a-t", "小猫咪",    "v_eng_w_cat.wav", "mat", "dog", "cat|凯特|猫|小猫",         1, true,  4 },
    { "dog", "d-o-g", "小狗狗",    "v_eng_w_dog.wav", "cat", "sun", "dog|道格|狗|小狗",         1, true,  5 },
    { "sun", "s-u-n", "大太阳",    "v_eng_w_sun.wav", "dog", "cat", "sun|桑|太阳",              1, true,  3 },
    { "pig", "p-i-g", "粉小猪",    "v_eng_w_pig.wav", "dog", "bug", "pig|皮格|猪|小猪",         1, true,  0 },
    { "hen", "h-e-n", "大母鸡",    "v_eng_w_hen.wav", "pig", "bat", "hen|哼|母鸡|小鸡",         1, true,  0 },
    { "fox", "f-o-x", "小狐狸",    "v_eng_w_fox.wav", "dog", "cat", "fox|福克斯|狐狸|小狐狸",   1, true,  4 },
    { "bug", "b-u-g", "小虫子",    "v_eng_w_bug.wav", "pig", "bat", "bug|巴格|虫|虫子",         1, true,  0 },
    { "bat", "b-a-t", "小蝙蝠",    "v_eng_w_bat.wav", "cat", "mat", "bat|拜特|蝙蝠|球拍",       1, true,  0 },
    { "map", "m-a-p", "藏宝图",    "v_eng_w_map.wav", "mat", "tap", "map|迈普|地图|藏宝图",     1, true,  1 },

    /* Stage 2 (扩展音 e,f,h,j,k,l,r + 颜色与食物 8词 = 15项) */
    { "e",   "e",     "哎 · 鸡蛋", "v_eng_e.wav",     "a",   "i",   "e|yi|哎|鹅",               2, false, 0 },
    { "f",   "f",     "夫 · 轻咬", "v_eng_f.wav",     "v",   "t",   "f|ef|夫",                  2, false, 0 },
    { "h",   "h",     "呵 · 哈气", "v_eng_h.wav",     "n",   "k",   "h|呵|哈",                  2, false, 0 },
    { "j",   "j",     "杰 · 跳跃", "v_eng_j.wav",     "g",   "y",   "j|杰|鸡",                  2, false, 0 },
    { "k",   "k",     "磕 · 风筝", "v_eng_k.wav",     "c",   "h",   "k|kei|磕|开",              2, false, 0 },
    { "l",   "l",     "勒 · 舌尖", "v_eng_l.wav",     "i",   "r",   "l|el|勒|了",               2, false, 0 },
    { "r",   "r",     "若 · 汽车", "v_eng_r.wav",     "l",   "n",   "r|ar|若|啊",               2, false, 0 },
    { "red", "r-e-d", "红苹果",    "v_eng_w_red.wav", "bed", "big", "red|瑞德|红|红色",         2, true,  2 },
    { "big", "b-i-g", "大大的",    "v_eng_w_big.wav", "pig", "bug", "big|比格|大|大的",         2, true,  0 },
    { "egg", "e-g-g", "大鸡蛋",    "v_eng_w_egg.wav", "red", "jam", "egg|艾格|蛋|鸡蛋",         2, true,  0 },
    { "jam", "j-a-m", "甜果酱",    "v_eng_w_jam.wav", "egg", "cup", "jam|杰姆|果酱",            2, true,  2 },
    { "cup", "c-u-p", "小水杯",    "v_eng_w_cup.wav", "bus", "hat", "cup|卡普|杯|水杯",         2, true,  0 },
    { "hat", "h-a-t", "小帽子",    "v_eng_w_hat.wav", "cat", "bat", "hat|海特|帽|帽子",         2, true,  0 },
    { "bed", "b-e-d", "小木床",    "v_eng_w_bed.wav", "red", "bus", "bed|拜德|床|小床",         2, true,  1 },
    { "bus", "b-u-s", "大巴士",    "v_eng_w_bus.wav", "cup", "bug", "bus|巴斯|巴士|公交",       2, true,  0 },

    /* Stage 3 (26字母全开 q,u,v,w,x,y,z + 冒险与高频 6词 = 13项) */
    { "q",   "q",     "阔 · 女王", "v_eng_q.wav",     "p",   "o",   "q|qiu|阔|球",              3, false, 0 },
    { "u",   "u",     "阿 · 向上", "v_eng_u.wav",     "n",   "v",   "u|you|阿|优",              3, false, 0 },
    { "v",   "v",     "呜 · 蜜蜂", "v_eng_v.wav",     "w",   "u",   "v|vi|呜|微",               3, false, 0 },
    { "w",   "w",     "喔 · 大风", "v_eng_w.wav",     "m",   "v",   "w|喔|大风",                3, false, 0 },
    { "x",   "x",     "克斯 · 礼盒","v_eng_x.wav",    "z",   "s",   "x|克斯|叉",                3, false, 0 },
    { "y",   "y",     "耶 · 黄色", "v_eng_y.wav",     "v",   "j",   "y|wai|耶|歪",              3, false, 0 },
    { "z",   "z",     "滋 · 拉链", "v_eng_z.wav",     "s",   "x",   "z|zi|滋|字",               3, false, 0 },
    { "box", "b-o-x", "宝箱盒",    "v_eng_w_box.wav", "fox", "bus", "box|博克斯|盒子|宝箱",     3, true,  0 },
    { "van", "v-a-n", "面包车",    "v_eng_w_van.wav", "bus", "sun", "van|范|万|面包车|货车",    3, true,  0 },
    { "zip", "z-i-p", "拉拉链",    "v_eng_w_zip.wav", "pin", "box", "zip|吉普|拉链",            3, true,  0 },
    { "web", "w-e-b", "蜘蛛网",    "v_eng_w_web.wav", "bed", "red", "web|韦伯|网|蜘蛛网",       3, true,  0 },
    { "run", "r-u-n", "快快跑",    "v_eng_w_run.wav", "sun", "hop", "run|润|跑|快跑",           3, true,  0 },
    { "hop", "h-o-p", "跳一跳",    "v_eng_w_hop.wav", "run", "cup", "hop|霍普|跳|蹦跳",         3, true,  0 },
};

const McHanziItem MC_HANZI_ITEMS[MC_HANZI_COUNT] = {
    /* 原有 24 个经典字 (0..23): 保留原语音文件名与图标，新增趣味组词填空 */
    { "火", "火焰",   "v_hz_00.wav", "水", "木", MC_FX_FIRE, -1, 0, "_ 焰 山", "红通通好热" },
    { "水", "水花",   "v_hz_01.wav", "火", "云", MC_FX_RAIN, -1, 8, "_ 果 糖", "酸甜真好吃" },
    { "电", "闪电",   "v_hz_02.wav", "云", "风", MC_FX_BOLT, -1, 2, "手 _ 筒", "照亮黑夜路" },
    { "风", "大风",   "v_hz_03.wav", "雨", "云", MC_FX_WIND, -1, 8, "放 _ 筝", "天上飞高高" },
    { "雨", "下雨",   "v_hz_04.wav", "雪", "风", MC_FX_RAIN, -1, 1, "打 _ 伞", "嘀嗒落下来" },
    { "雪", "白雪",   "v_hz_05.wav", "雨", "云", MC_FX_SNOW, -1, 1, "堆 _ 人", "冬天白胖胖" },
    { "云", "白云",   "v_hz_06.wav", "雪", "星", MC_FX_WIND, -1, 1, "_ 朵 飘", "蓝天白棉花" },
    { "星", "星星",   "v_hz_07.wav", "光", "云", MC_FX_GOLD, -1, 6, "流 _ 雨", "夜空划过去" },
    { "龙", "紫晶飞龙", "v_hz_08.wav", "鸟", "鱼", MC_FX_FIRE,  1, 0, "小 恐 _", "会飞的大兽" },
    { "鱼", "小金鱼", "v_hz_09.wav", "鸟", "猫", MC_FX_RAIN, -1, 5, "小 金 _", "水里吐泡泡" },
    { "鸟", "小飞鸟", "v_hz_10.wav", "鱼", "蜂", MC_FX_WIND,  8, 0, "啄 木 _", "大树好医生" },
    { "猫", "小橘猫", "v_hz_11.wav", "狼", "狐", MC_FX_GOLD, 28, 0, "小 花 _", "喵喵捉老鼠" },
    { "狼", "小灰狼", "v_hz_12.wav", "猫", "熊", MC_FX_GOLD, 11, 0, "大 _ 狗", "汪汪看大门" },
    { "狐", "小狐狸", "v_hz_13.wav", "狼", "猫", MC_FX_GOLD, 12, 0, "小 _ 狸", "聪明大尾巴" },
    { "蜂", "小蜜蜂", "v_hz_14.wav", "鸟", "熊", MC_FX_GOLD, 23, 0, "小 蜜 _", "嗡嗡去采蜜" },
    { "熊", "大熊猫", "v_hz_15.wav", "猫", "狼", MC_FX_GOLD, 13, 0, "大 _ 猫", "黑白爱吃竹" },
    { "森", "大森林", "v_hz_16.wav", "石", "火", MC_FX_LEAF, -1, 4, "_ 林 王", "三棵树真密" },
    { "石", "大石头", "v_hz_17.wav", "金", "森", MC_FX_GOLD,  0, 0, "_ 头 剪", "剪刀布游戏" },
    { "金", "大金块", "v_hz_18.wav", "石", "光", MC_FX_GOLD, -1, 7, "小 _ 币", "亮晶晶宝贝" },
    { "光", "太阳光", "v_hz_19.wav", "星", "火", MC_FX_GOLD, -1, 3, "阳 _ 照", "暖暖亮堂堂" },
    { "剑", "宝石剑", "v_hz_20.wav", "盾", "石", MC_FX_BOLT, -1, 2, "舞 宝 _", "长长像铁刃" },
    { "盾", "大盾牌", "v_hz_21.wav", "剑", "金", MC_FX_GOLD, -1, 7, "防 御 _", "举起挡攻击" },
    { "飞", "飞起来", "v_hz_22.wav", "跳", "鸟", MC_FX_WIND, -1, 9, "大 _ 机", "呼呼上蓝天" },
    { "跳", "跳一跳", "v_hz_23.wav", "飞", "猫", MC_FX_GOLD, 24, 0, "_ 绳 玩", "双脚离地面" },

    /* 新增主题 1: 自然天文 (10字: 24..33) */
    { "山", "高山",   "v_hz_24.wav", "川", "石", MC_FX_GOLD, 27, 0, "爬 高 _", "高高顶着云" },
    { "川", "山川",   "v_hz_25.wav", "山", "水", MC_FX_RAIN, -1, 8, "山 _ 美", "三条大河水" },
    { "海", "大海",   "v_hz_26.wav", "河", "云", MC_FX_RAIN, 25, 0, "大 _ 龟", "蓝蓝宽又深" },
    { "月", "月亮",   "v_hz_27.wav", "日", "星", MC_FX_GOLD, -1, 6, "_ 亮 船", "弯弯挂夜空" },
    { "日", "红日",   "v_hz_28.wav", "月", "目", MC_FX_FIRE, -1, 3, "生 _ 歌", "点蜡烛许愿" },
    { "木", "木头",   "v_hz_29.wav", "林", "禾", MC_FX_LEAF, -1, 4, "搭 积 _", "拼出大城堡" },
    { "林", "树林",   "v_hz_30.wav", "木", "森", MC_FX_LEAF, -1, 4, "竹 _ 里", "两棵树并排" },
    { "草", "小草",   "v_hz_31.wav", "花", "叶", MC_FX_LEAF,  5, 0, "绿 _ 地", "小羊爱吃它" },
    { "花", "鲜花",   "v_hz_32.wav", "草", "树", MC_FX_LEAF, 29, 0, "小 _ 朵", "五颜六色香" },
    { "树", "大树",   "v_hz_33.wav", "木", "草", MC_FX_LEAF, -1, 4, "大 _ 叶", "沙沙遮太阳" },

    /* 新增主题 2: 动物朋友 (10字: 34..43) */
    { "羊", "小绵羊", "v_hz_34.wav", "牛", "马", MC_FX_GOLD,  5, 0, "小 绵 _", "咩咩卷卷毛" },
    { "牛", "大奶牛", "v_hz_35.wav", "羊", "马", MC_FX_GOLD,  4, 0, "喝 _ 奶", "哞哞白又香" },
    { "马", "小白马", "v_hz_36.wav", "牛", "鸟", MC_FX_WIND, 34, 0, "骑 木 _", "哒哒跑得快" },
    { "猪", "粉小猪", "v_hz_37.wav", "狗", "猫", MC_FX_GOLD,  3, 0, "小 肥 _", "哼哼大鼻子" },
    { "鸡", "小公鸡", "v_hz_38.wav", "鱼", "马", MC_FX_GOLD, 17, 0, "_ 蛋 卷", "咯咯下的蛋" },
    { "狗", "小花狗", "v_hz_39.wav", "猫", "狼", MC_FX_GOLD, 11, 0, "_ 骨 头", "汪汪最爱啃" },
    { "虫", "毛毛虫", "v_hz_40.wav", "鱼", "蜂", MC_FX_LEAF, 20, 0, "毛 毛 _", "爬呀变蝴蝶" },
    { "龟", "珊瑚海龟", "v_hz_41.wav", "鱼", "兔", MC_FX_RAIN, 29, 0, "小 乌 _", "背着硬硬壳" },
    { "兔", "小白兔", "v_hz_42.wav", "猫", "龟", MC_FX_GOLD, 5, 0, "小 白 _", "长耳爱萝卜" },
    { "猴", "小猴子", "v_hz_43.wav", "狗", "猫", MC_FX_LEAF, 2, 0, "美 _ 王", "齐天大圣呀" },

    /* 新增主题 3: 颜色数字与方位 (20字: 44..63) */
    { "红", "大红花", "v_hz_44.wav", "绿", "蓝", MC_FX_FIRE, 8, 0, "西 _ 柿", "圆圆像苹果" },
    { "黄", "金黄色", "v_hz_45.wav", "红", "白", MC_FX_GOLD, 23, 0, "小 _ 瓜", "脆脆的蔬菜" },
    { "蓝", "蓝天空", "v_hz_46.wav", "绿", "黄", MC_FX_RAIN,  9, 0, "_ 莓 果", "酸甜像大海" },
    { "绿", "绿树叶", "v_hz_47.wav", "蓝", "黑", MC_FX_LEAF,  6, 0, "青 _ 草", "春天嫩嫩色" },
    { "白", "白雪花", "v_hz_48.wav", "黑", "红", MC_FX_SNOW, 22, 0, "大 _ 菜", "像云像雪色" },
    { "黑", "黑夜晚", "v_hz_49.wav", "红", "黄", MC_FX_BOLT,  7, 0, "_ 夜 空", "太阳下山了" },
    { "大", "大象",   "v_hz_50.wav", "小", "天", MC_FX_GOLD, 13, 0, "长 _ 了", "快快变高壮" },
    { "小", "小蚂蚁", "v_hz_51.wav", "大", "少", MC_FX_GOLD, 23, 0, "_ 蝌 蚪", "水里找妈妈" },
    { "多", "好多星", "v_hz_52.wav", "少", "大", MC_FX_GOLD, -1, 6, "许 _ 书", "一堆又一堆" },
    { "少", "很少",   "v_hz_53.wav", "多", "小", MC_FX_WIND, 15, 0, "缺 _ 了", "不够用啦呀" },
    { "上", "上楼梯", "v_hz_54.wav", "下", "土", MC_FX_WIND, 21, 0, "早 _ 好", "太阳升起来" },
    { "下", "下雪啦", "v_hz_55.wav", "上", "不", MC_FX_RAIN, -1, 1, "落 _ 来", "树叶飘地面" },
    { "左", "左手",   "v_hz_56.wav", "右", "在", MC_FX_GOLD, 12, 0, "_ 右 看", "过马路先看" },
    { "右", "右手",   "v_hz_57.wav", "左", "石", MC_FX_GOLD, 13, 0, "左 _ 看", "过马路再看" },
    { "中", "中间",   "v_hz_58.wav", "口", "日", MC_FX_GOLD, -1, 7, "_ 午 饭", "十二点吃饭" },
    { "前", "前面",   "v_hz_59.wav", "后", "剪", MC_FX_WIND, 25, 0, "_ 进 呀", "迈步勇敢走" },
    { "后", "后面",   "v_hz_60.wav", "前", "石", MC_FX_WIND, 7, 0, "_ 脑 勺", "脖子上面背" },
    { "天", "蓝天",   "v_hz_61.wav", "大", "夫", MC_FX_WIND, -1, 3, "_ 空 蓝", "云朵飘上面" },
    { "地", "大地",   "v_hz_62.wav", "他", "池", MC_FX_LEAF,  0, 0, "_ 球 仪", "我们住上面" },
    { "人", "超人",   "v_hz_63.wav", "入", "八", MC_FX_GOLD,  2, 0, "机 器 _", "会走会说话" },

    /* 新增主题 4: 生活与冒险 (20字: 64..83) */
    { "口", "张大口", "v_hz_64.wav", "日", "中", MC_FX_FIRE, 34, 0, "_ 袋 里", "裤子装东西" },
    { "手", "小手",   "v_hz_65.wav", "毛", "千", MC_FX_GOLD, 13, 0, "拍 拍 _", "鼓掌啪啪响" },
    { "足", "足球",   "v_hz_66.wav", "走", "是", MC_FX_BOLT, 18, 0, "踢 _ 球", "绿草场奔跑" },
    { "目", "目光",   "v_hz_67.wav", "日", "木", MC_FX_GOLD, 16, 0, "节 _ 单", "看表演清单" },
    { "耳", "耳朵",   "v_hz_68.wav", "目", "口", MC_FX_GOLD, 12, 0, "_ 朵 长", "听声音宝贝" },
    { "心", "开心",   "v_hz_69.wav", "必", "火", MC_FX_GOLD, 9, 0, "开 _ 笑", "胸口扑通跳" },
    { "家", "回家",   "v_hz_70.wav", "宝", "客", MC_FX_GOLD,  2, 0, "回 _ 啦", "爸妈等我呢" },
    { "门", "大门",   "v_hz_71.wav", "问", "闪", MC_FX_GOLD, 0, 0, "敲 敲 _", "咚咚谁来啦" },
    { "车", "汽车",   "v_hz_72.wav", "东", "电", MC_FX_BOLT, 18, 0, "小 汽 _", "四个轮子跑" },
    { "船", "小帆船", "v_hz_73.wav", "车", "水", MC_FX_RAIN, -1, 8, "划 小 _", "水上摇呀摇" },
    { "书", "故事书", "v_hz_74.wav", "画", "笔", MC_FX_GOLD, 2, 0, "背 _ 包", "上学装课本" },
    { "画", "画画",   "v_hz_75.wav", "书", "田", MC_FX_GOLD,  9, 0, "动 _ 片", "电视最爱看" },
    { "歌", "唱歌",   "v_hz_76.wav", "哥", "欢", MC_FX_WIND,  8, 0, "唱 _ 声", "啦啦真好听" },
    { "笑", "哈哈笑", "v_hz_77.wav", "哭", "竹", MC_FX_GOLD, 10, 0, "哈 哈 _", "弯弯像月牙" },
    { "跑", "快快跑", "v_hz_78.wav", "跳", "抱", MC_FX_WIND, 12, 0, "赛 _ 赢", "迈开脚加速" },
    { "看", "看一看", "v_hz_79.wav", "听", "着", MC_FX_GOLD, 33, 0, "_ 电 影", "用眼睛观察" },
    { "听", "听故事", "v_hz_80.wav", "看", "说", MC_FX_WIND,  9, 0, "_ 音 乐", "用耳朵感受" },
    { "吃", "吃苹果", "v_hz_81.wav", "喝", "吹", MC_FX_GOLD, 13, 0, "_ 蛋 糕", "张嘴香喷喷" },
    { "玩", "玩游戏", "v_hz_82.wav", "球", "现", MC_FX_GOLD, 10, 0, "_ 游 戏", "开心做活动" },
    { "友", "好朋友", "v_hz_83.wav", "又", "发", MC_FX_GOLD, 17, 0, "好 朋 _", "拉手一起玩" },
};

/* ---- Math Question Curated Tables ---- */

typedef struct {
    uint8_t t0, t1, t2, ans;
    int8_t  step;
} McMathSeqDef;

static const McMathSeqDef MATH_SEQS[24] = {
    /* +1 ascending */
    {  3,  4,  5,  6,  1 }, {  7,  8,  9, 10,  1 }, { 11, 12, 13, 14,  1 },
    /* +2 even/odd */
    {  2,  4,  6,  8,  2 }, {  1,  3,  5,  7,  2 }, {  4,  6,  8, 10,  2 },
    {  6,  8, 10, 12,  2 }, {  3,  5,  7,  9,  2 }, {  5,  7,  9, 11,  2 },
    {  8, 10, 12, 14,  2 }, { 10, 12, 14, 16,  2 },
    /* +3 skip counting */
    {  1,  4,  7, 10,  3 }, {  3,  6,  9, 12,  3 }, {  2,  5,  8, 11,  3 },
    {  6,  9, 12, 15,  3 },
    /* +5 counting */
    {  5, 10, 15, 20,  5 },
    /* -1 / -2 / -3 descending */
    {  9,  8,  7,  6, -1 }, { 12, 11, 10,  9, -1 },
    { 10,  8,  6,  4, -2 }, { 12, 10,  8,  6, -2 }, { 14, 12, 10,  8, -2 },
    {  9,  7,  5,  3, -2 }, { 12,  9,  6,  3, -3 }, { 15, 12,  9,  6, -3 },
};

static const uint8_t MATH_MUL_PAIRS[12][2] = {
    {2, 2}, {2, 3}, {3, 2}, {2, 4}, {4, 2}, {3, 3},
    {2, 5}, {3, 4}, {4, 3}, {3, 5}, {4, 4}, {4, 5},
};

typedef struct {
    uint8_t total;
    uint8_t groups;
    const char *prompt;
} McMathDivDef;

static const McMathDivDef MATH_DIVS[12] = {
    {  4, 2, "4个苹果分2人" },
    {  6, 2, "6个分2人"     },
    {  6, 3, "6颗星分3人"   },
    {  8, 2, "8个苹果分2人" },
    {  8, 4, "8颗星分4人"   },
    {  9, 3, "9块糖分3人"   },
    { 10, 2, "10个币分2人"  },
    { 10, 5, "10颗星分5人"  },
    { 12, 3, "12块糖分3人"  },
    { 12, 4, "12个果分4人"  },
    { 15, 3, "15颗星分3人"  },
    { 16, 4, "16块糖分4人"  },
};

typedef struct {
    uint8_t a, b, ans;
    const char *prompt;
    const char *sub;
} McMathStoryDef;

static const McMathStoryDef MATH_STORIES[12] = {
    {  5, 4,  9, "小狐捡星星 5+4", "一共有几颗" },
    {  9, 3,  6, "熊猫吃竹笋 9-3", "还剩几根"   },
    {  4, 6, 10, "海豚吹泡泡 4+6", "一共几个"   },
    {  8, 5, 13, "小猪摘苹果 8+5", "一共摘几个" },
    { 12, 4,  8, "熊猫啃竹子 12-4",  "还剩几根"   },
    {  7, 6, 13, "小狐狸找星 7+6",   "一共几颗星" },
    {  9, 5, 14, "蜜蜂采花蜜 9+5",   "一共采几朵" },
    { 11, 3,  8, "小猪拔萝卜 11-3",  "地里剩几根" },
    {  6, 7, 13, "小猫钓金鱼 6+7",   "一共钓几条" },
    { 14, 6,  8, "企鹅滑冰块 14-6",  "还剩几块冰" },
    {  8, 7, 15, "小恐龙捡蛋 8+7",   "一共有几颗" },
    { 15, 7,  8, "小侦探找币 15-7",  "还差几枚"   },
};

/* ---- Metadata Helpers ---- */

int mc_learn_math_mode_count(void) {
    return MC_MATH_MODE_COUNT;
}

const char *mc_learn_math_mode_name(int mode) {
    static const char *NAMES[MC_MATH_MODE_COUNT] = {
        "10内加减", "20进退位", "大小规律", "故事乘除"
    };
    int m = ((mode % MC_MATH_MODE_COUNT) + MC_MATH_MODE_COUNT) % MC_MATH_MODE_COUNT;
    return NAMES[m];
}

int mc_learn_hanzi_mode_count(void) {
    return MC_HANZI_MODE_COUNT;
}

const char *mc_learn_hanzi_mode_name(int mode) {
    static const char *NAMES[MC_HANZI_MODE_COUNT] = {
        "听音找字", "组词填空"
    };
    int m = ((mode % MC_HANZI_MODE_COUNT) + MC_HANZI_MODE_COUNT) % MC_HANZI_MODE_COUNT;
    return NAMES[m];
}

const char *mc_learn_eng_stage_name(int stage) {
    static const char *NAMES[MC_ENG_STAGE_COUNT] = {
        "基础6音", "进阶词", "扩展音", "26字母"
    };
    if (stage < 0) stage = 0;
    if (stage >= MC_ENG_STAGE_COUNT) stage = MC_ENG_STAGE_COUNT - 1;
    return NAMES[stage];
}

int mc_learn_eng_stage_item_count(int stage) {
    if (stage < 0) stage = 0;
    if (stage >= MC_ENG_STAGE_COUNT) stage = MC_ENG_STAGE_COUNT - 1;
    int cnt = 0;
    for (int i = 0; i < MC_ENG_COUNT; i++) {
        if (MC_ENG_ITEMS[i].stage <= (uint8_t)stage) cnt++;
    }
    return cnt;
}

bool mc_learn_math_is_visual10(const McLearnState *ln) {
    if (!ln) return false;
    if (ln->math_op == MC_MATH_OP_ADD) {
        return ln->math_a >= 1 && ln->math_a <= 6 &&
               ln->math_b >= 1 && ln->math_b <= 6 &&
               ln->math_ans >= 2 && ln->math_ans <= 10;
    }
    if (ln->math_op == MC_MATH_OP_SUB) {
        return ln->math_a >= 2 && ln->math_a <= 10 &&
               ln->math_b >= 1 && ln->math_b < ln->math_a &&
               ln->math_ans >= 1 && ln->math_ans <= 9;
    }
    return false;
}

/* ---- Core Question Generation ---- */

static uint32_t learn_hash(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

static void place_choices(McLearnState *ln, const char *ans, const char *d1, const char *d2, uint32_t seed) {
    int cslot = (int)(seed % 3u);
    ln->correct_slot = cslot;
    int s1 = (cslot + 1 + (int)((seed >> 3) & 1u)) % 3;
    int s2 = 3 - cslot - s1;
    snprintf(ln->choices[cslot], sizeof(ln->choices[cslot]), "%.15s", ans);
    snprintf(ln->choices[s1], sizeof(ln->choices[s1]), "%.15s", d1);
    snprintf(ln->choices[s2], sizeof(ln->choices[s2]), "%.15s", d2);
}

static void make_num_distractors(int ans, int min_v, int max_v, uint32_t seed, int *out_d1, int *out_d2) {
    static const int OFFSETS[6][2] = {
        { -1,  1 }, { -2,  1 }, { -1,  2 },
        {  1,  2 }, { -2, -1 }, { -3,  2 },
    };
    int oi = (int)(seed % 6u);
    int d1 = ans + OFFSETS[oi][0];
    int d2 = ans + OFFSETS[oi][1];
    if (d1 < min_v || d1 > max_v || d1 == ans) d1 = (ans + 1 <= max_v) ? (ans + 1) : (ans - 1);
    if (d2 < min_v || d2 > max_v || d2 == ans || d2 == d1) {
        int cand[6] = { ans + 2, ans - 2, ans + 1, ans - 1, ans + 3, ans - 3 };
        for (int i = 0; i < 6; i++) {
            if (cand[i] >= min_v && cand[i] <= max_v && cand[i] != ans && cand[i] != d1) {
                d2 = cand[i];
                break;
            }
        }
    }
    if (d2 == ans || d2 == d1) {
        for (int v = min_v; v <= max_v; v++) {
            if (v != ans && v != d1) { d2 = v; break; }
        }
    }
    *out_d1 = d1;
    *out_d2 = d2;
}

static void gen_math_question(McLearnState *ln, uint32_t seed) {
    int mode = ((ln->sub_mode % MC_MATH_MODE_COUNT) + MC_MATH_MODE_COUNT) % MC_MATH_MODE_COUNT;
    int prev_op  = ln->math_op;
    int prev_a   = ln->math_a;
    int prev_b   = ln->math_b;
    int prev_ans = ln->math_ans;

    int op = MC_MATH_OP_ADD;
    int a = 2, b = 2, ans = 4;

    if (mode == 0) {
        /* Mode 0: 10以内趣味加减 (richer non-repeating pool, visual-safe a,b<=6 for add, a<=10 for sub) */
        for (int attempt = 0; attempt < 6; attempt++) {
            uint32_t s = learn_hash(seed + (uint32_t)attempt * 0x9e3779b9u);
            op = (int)(s & 1u);
            if (op == MC_MATH_OP_ADD) {
                a = 1 + (int)((s >> 2) % 6u); /* 1..6 */
                int max_b = 10 - a;
                if (max_b > 6) max_b = 6;
                b = 1 + (int)((s >> 6) % (uint32_t)max_b);
                ans = a + b;
            } else {
                a = 3 + (int)((s >> 2) % 8u); /* 3..10 */
                b = 1 + (int)((s >> 6) % (uint32_t)(a - 1));
                ans = a - b;
            }
            if (!(op == prev_op && a == prev_a && b == prev_b)) break;
        }
        unsigned ua = (unsigned)a % 100u;
        unsigned ub = (unsigned)b % 100u;
        if (op == MC_MATH_OP_ADD) {
            snprintf(ln->prompt_main, sizeof(ln->prompt_main), "%u + %u = ?", ua, ub);
            snprintf(ln->prompt_sub, sizeof(ln->prompt_sub), "合起来有几个");
            snprintf(ln->voice_clip, sizeof(ln->voice_clip), "v_math_add.wav");
        } else {
            snprintf(ln->prompt_main, sizeof(ln->prompt_main), "%u - %u = ?", ua, ub);
            snprintf(ln->prompt_sub, sizeof(ln->prompt_sub), "还剩几个");
            snprintf(ln->voice_clip, sizeof(ln->voice_clip), "v_math_sub.wav");
        }
    } else if (mode == 1) {
        /* Mode 1: 20以内进退位加减 + 直观凑十/破十小贴士 */
        for (int attempt = 0; attempt < 6; attempt++) {
            uint32_t s = learn_hash(seed + (uint32_t)attempt * 0x9e3779b9u);
            op = (int)(s & 1u);
            if (op == MC_MATH_OP_ADD) {
                /* Genuine carry addition: a in 2..9, b in (11-a)..9 => sum 11..18 */
                a = 2 + (int)((s >> 2) % 8u);
                int min_b = 11 - a;
                int span = 9 - min_b + 1;
                b = min_b + (int)((s >> 6) % (uint32_t)span);
                ans = a + b;
            } else {
                /* Genuine borrow subtraction: a in 11..18, b in (a-9)..9 => diff 2..9 */
                a = 11 + (int)((s >> 2) % 8u);
                int min_b = (a - 10) + 1;
                int span = 9 - min_b + 1;
                b = min_b + (int)((s >> 6) % (uint32_t)span);
                ans = a - b;
            }
            if (!(op == prev_op && a == prev_a && b == prev_b)) break;
        }
        unsigned ua = (unsigned)a % 100u;
        unsigned ub = (unsigned)b % 100u;
        if (op == MC_MATH_OP_ADD) {
            unsigned hi = (ua >= ub) ? ua : ub;
            unsigned lo = (ua >= ub) ? ub : ua;
            unsigned need = (10u - hi) % 10u;
            unsigned rem = (lo - need) % 10u;
            snprintf(ln->prompt_main, sizeof(ln->prompt_main), "%u + %u = ?", ua, ub);
            snprintf(ln->prompt_sub, sizeof(ln->prompt_sub), "凑十: %u+%u+%u", hi % 10u, need, rem);
            snprintf(ln->voice_clip, sizeof(ln->voice_clip), "v_math_add20.wav");
        } else {
            unsigned ones = (ua - 10u) % 10u;
            unsigned rest = (ub - ones) % 10u;
            snprintf(ln->prompt_main, sizeof(ln->prompt_main), "%u - %u = ?", ua, ub);
            snprintf(ln->prompt_sub, sizeof(ln->prompt_sub), "先减%u再减%u", ones, rest);
            snprintf(ln->voice_clip, sizeof(ln->voice_clip), "v_math_sub20.wav");
        }
    } else if (mode == 2) {
        /* Mode 2: 比大小 (op=3) & 找规律填数 (op=4) 轮换 */
        if (ln->q_idx & 1) {
            op = MC_MATH_OP_CMP;
            bool is_expr = ((seed >> 1) & 1u) != 0;
            int rel = (int)((seed >> 2) % 3u); /* 0: >, 1: <, 2: = */
            if (!is_expr) {
                for (int attempt = 0; attempt < 6; attempt++) {
                    uint32_t s = learn_hash(seed + (uint32_t)attempt * 0x517cc1b7u);
                    a = 2 + (int)((s >> 4) % 18u); /* 2..19 */
                    if (rel == 2) {
                        b = a;
                    } else if (rel == 0) {
                        int diff = 1 + (int)((s >> 10) % 5u);
                        b = (a - diff >= 1) ? (a - diff) : 1;
                        if (b == a) a = b + 1;
                    } else {
                        int diff = 1 + (int)((s >> 10) % 5u);
                        b = (a + diff <= 20) ? (a + diff) : 20;
                        if (b == a) a = b - 1;
                    }
                    if (!(prev_op == MC_MATH_OP_CMP && a == prev_a && b == prev_b)) break;
                }
                snprintf(ln->prompt_main, sizeof(ln->prompt_main), "%u  ?  %u",
                         (unsigned)a % 100u, (unsigned)b % 100u);
            } else {
                int x = 2 + (int)((seed >> 4) % 8u);  /* 2..9 */
                int y = 1 + (int)((seed >> 8) % 7u);  /* 1..7 */
                bool use_sub = ((seed >> 12) & 1u) != 0 && x > y + 1;
                a = use_sub ? (x - y) : (x + y);
                if (rel == 2) {
                    b = a;
                } else if (rel == 0) {
                    int diff = 1 + (int)((seed >> 14) % 3u);
                    b = (a - diff >= 1) ? (a - diff) : 1;
                } else {
                    int diff = 1 + (int)((seed >> 14) % 3u);
                    b = (a + diff <= 20) ? (a + diff) : 20;
                }
                snprintf(ln->prompt_main, sizeof(ln->prompt_main), "%u%c%u ? %u",
                         (unsigned)x % 100u, use_sub ? '-' : '+',
                         (unsigned)y % 100u, (unsigned)b % 100u);
            }
            ans = (a > b) ? MC_MATH_CMP_GT : (a < b) ? MC_MATH_CMP_LT : MC_MATH_CMP_EQ;
            snprintf(ln->prompt_sub, sizeof(ln->prompt_sub), "谁更大呢");
            snprintf(ln->voice_clip, sizeof(ln->voice_clip), "v_math_cmp.wav");

            ln->math_op  = op;
            ln->math_a   = a;
            ln->math_b   = b;
            ln->math_ans = ans;
            /* Fixed 3-choice order: ">", "<", "=" */
            snprintf(ln->choices[0], sizeof(ln->choices[0]), ">");
            snprintf(ln->choices[1], sizeof(ln->choices[1]), "<");
            snprintf(ln->choices[2], sizeof(ln->choices[2]), "=");
            ln->correct_slot = (ans == MC_MATH_CMP_GT) ? 0 : (ans == MC_MATH_CMP_LT) ? 1 : 2;
            return;
        } else {
            op = MC_MATH_OP_SEQ;
            int idx = (int)((seed >> 2) % 24u);
            if (prev_op == MC_MATH_OP_SEQ &&
                MATH_SEQS[idx].t0 == (uint8_t)prev_a &&
                MATH_SEQS[idx].ans == (uint8_t)prev_ans) {
                idx = (idx + 1) % 24;
            }
            const McMathSeqDef *sq = &MATH_SEQS[idx];
            a = sq->t0;
            b = sq->step;
            ans = sq->ans;
            snprintf(ln->prompt_main, sizeof(ln->prompt_main), "%u, %u, %u, ?",
                     (unsigned)sq->t0 % 100u, (unsigned)sq->t1 % 100u, (unsigned)sq->t2 % 100u);
            snprintf(ln->prompt_sub, sizeof(ln->prompt_sub), "按规律填数");
            snprintf(ln->voice_clip, sizeof(ln->voice_clip), "v_math_seq.wav");
        }
    } else {
        /* Mode 3: 冒险故事应用 & 乘除启蒙 (轮换: 分组乘 / 均分除 / 冒险故事加减) */
        int sub = ln->q_idx % 3;
        if (sub == 1) {
            op = MC_MATH_OP_MUL;
            int pi = (int)((seed >> 2) % 12u);
            if (prev_op == MC_MATH_OP_MUL &&
                MATH_MUL_PAIRS[pi][0] == (uint8_t)prev_a &&
                MATH_MUL_PAIRS[pi][1] == (uint8_t)prev_b) {
                pi = (pi + 1) % 12;
            }
            a = MATH_MUL_PAIRS[pi][0];
            b = MATH_MUL_PAIRS[pi][1];
            ans = a * b;
            snprintf(ln->prompt_main, sizeof(ln->prompt_main), "%u组 每组%u个",
                     (unsigned)a % 100u, (unsigned)b % 100u);
            snprintf(ln->prompt_sub, sizeof(ln->prompt_sub), "一共有几个");
            snprintf(ln->voice_clip, sizeof(ln->voice_clip), "v_math_mul.wav");
        } else if (sub == 2) {
            op = MC_MATH_OP_DIV;
            int di = (int)((seed >> 2) % 12u);
            if (prev_op == MC_MATH_OP_DIV &&
                MATH_DIVS[di].total == (uint8_t)prev_a &&
                MATH_DIVS[di].groups == (uint8_t)prev_b) {
                di = (di + 1) % 12;
            }
            const McMathDivDef *dv = &MATH_DIVS[di];
            a = dv->total;
            b = dv->groups;
            ans = a / b;
            snprintf(ln->prompt_main, sizeof(ln->prompt_main), "%.31s", dv->prompt);
            snprintf(ln->prompt_sub, sizeof(ln->prompt_sub), "每人分几个");
            snprintf(ln->voice_clip, sizeof(ln->voice_clip), "v_math_div.wav");
        } else {
            op = MC_MATH_OP_STORY;
            int si = (int)((seed >> 2) % 12u);
            if (prev_op == MC_MATH_OP_STORY &&
                MATH_STORIES[si].a == (uint8_t)prev_a &&
                MATH_STORIES[si].b == (uint8_t)prev_b) {
                si = (si + 1) % 12;
            }
            const McMathStoryDef *st = &MATH_STORIES[si];
            a = st->a;
            b = st->b;
            ans = st->ans;
            snprintf(ln->prompt_main, sizeof(ln->prompt_main), "%.31s", st->prompt);
            snprintf(ln->prompt_sub, sizeof(ln->prompt_sub), "%.31s", st->sub);
            snprintf(ln->voice_clip, sizeof(ln->voice_clip), "v_math_story.wav");
        }
    }

    ln->math_op  = op;
    ln->math_a   = a;
    ln->math_b   = b;
    ln->math_ans = ans;

    int max_v = (mode == 0) ? 10 : 20;
    if (ans > max_v) max_v = ans + 3;
    int d1 = 1, d2 = 2;
    make_num_distractors(ans, 1, max_v, seed >> 5, &d1, &d2);

    char sa[16], s1[16], s2[16];
    snprintf(sa, sizeof(sa), "%d", ans);
    snprintf(s1, sizeof(s1), "%d", d1);
    snprintf(s2, sizeof(s2), "%d", d2);
    place_choices(ln, sa, s1, s2, seed >> 8);
}

void mc_learn_next_question(McAppState *app, uint64_t now_ms) {
    if (!app) return;
    McLearnState *ln = &app->learn;
    ln->selected_slot = -1;
    ln->answered_ok = false;
    ln->q_start_ms = now_ms;
    ln->next_q_at_ms = 0;
    ln->voice_listening = false;
    ln->voice_end_ms = 0;
    ln->seen_stt_seq = app->ai.stt_seq;
    ln->q_idx++;
    uint32_t seed = learn_hash((uint32_t)now_ms ^ (uint32_t)(ln->q_idx * 2654435761u));

    if (app->screen == MC_SCR_ENGLISH) {
        int stage = app->col.stats.eng_stage;
        if (stage < 0) stage = 0;
        if (stage >= MC_ENG_STAGE_COUNT) stage = MC_ENG_STAGE_COUNT - 1;
        ln->sub_mode = stage;

        int pool[MC_ENG_COUNT];
        int np = 0;
        for (int i = 0; i < MC_ENG_COUNT; i++) {
            if (MC_ENG_ITEMS[i].stage <= (uint8_t)stage) pool[np++] = i;
        }
        /* In Stage 0, warm up m -> a -> t -> mat first, then explore all Stage 0 phonics & blends! */
        int item_id = 0;
        if (stage == 0 && ln->q_idx <= 4) {
            item_id = (ln->q_idx - 1) % 4;
        } else if (np > 0) {
            int pick = (int)(seed % (uint32_t)np);
            if (pool[pick] == ln->eng_item_id && np > 1) pick = (pick + 1) % np;
            item_id = pool[pick];
        }
        ln->eng_item_id = item_id;
        const McEngItem *it = &MC_ENG_ITEMS[item_id];
        ln->is_blend = it->is_blend;
        snprintf(ln->prompt_main, sizeof(ln->prompt_main), "%.31s", it->tiles);
        snprintf(ln->prompt_sub, sizeof(ln->prompt_sub), "%.31s", it->cue);
        snprintf(ln->voice_clip, sizeof(ln->voice_clip), "%.47s", it->voice);
        place_choices(ln, it->answer, it->d1, it->d2, seed >> 4);
    } else if (app->screen == MC_SCR_MATH) {
        gen_math_question(ln, seed);
    } else if (app->screen == MC_SCR_HANZI) {
        int hmode = ((ln->sub_mode % MC_HANZI_MODE_COUNT) + MC_HANZI_MODE_COUNT) % MC_HANZI_MODE_COUNT;
        int hi = (int)(seed % (uint32_t)MC_HANZI_COUNT);
        if (hi == ln->hanzi_id) hi = (hi + 1) % MC_HANZI_COUNT;
        ln->hanzi_id = hi;
        const McHanziItem *it = &MC_HANZI_ITEMS[hi];
        if (hmode == MC_HANZI_MODE_FILL) {
            snprintf(ln->prompt_main, sizeof(ln->prompt_main), "%.31s", it->fill_tmpl);
            snprintf(ln->prompt_sub, sizeof(ln->prompt_sub), "%.31s", it->fill_hint);
            snprintf(ln->voice_clip, sizeof(ln->voice_clip), "v_hz_fill_mode.wav");
        } else {
            snprintf(ln->prompt_main, sizeof(ln->prompt_main), "%.31s", it->ch);
            snprintf(ln->prompt_sub, sizeof(ln->prompt_sub), "%.31s", it->word);
            snprintf(ln->voice_clip, sizeof(ln->voice_clip), "%.47s", it->voice);
        }
        place_choices(ln, it->ch, it->d1, it->d2, seed >> 4);
    }
    /* Schedule online voice listen cleanly after voice prompt plays (if Wi-Fi online) */
    ln->voice_arm_at_ms = now_ms + 3200;
}

/* ---- Voice STT Fuzzy Matcher ---- */

static void to_lower_copy(const char *src, char *dst, size_t n) {
    size_t i = 0;
    for (; src[i] && i + 1 < n; i++) {
        dst[i] = (char)tolower((unsigned char)src[i]);
    }
    dst[i] = '\0';
}

static bool is_all_ascii_alpha(const char *s) {
    if (!s || !s[0]) return false;
    for (const char *p = s; *p; p++) {
        if (!isalpha((unsigned char)*p)) return false;
    }
    return true;
}

static bool match_pipe_aliases(const char *lower_stt, const char *aliases) {
    if (!aliases || !aliases[0]) return false;
    char buf[160];
    snprintf(buf, sizeof(buf), "%.159s", aliases);
    char *p = buf;
    while (*p) {
        char *bar = strchr(p, '|');
        if (bar) *bar = '\0';
        if (*p) {
            /* Pure ASCII alphabetic tokens require word boundaries so "at" doesn't match "sat" or "cat" */
            if (is_all_ascii_alpha(p)) {
                size_t plen = strlen(p);
                const char *hit = strstr(lower_stt, p);
                while (hit) {
                    bool left_ok = (hit == lower_stt) || !isalpha((unsigned char)hit[-1]);
                    bool right_ok = !isalpha((unsigned char)hit[plen]);
                    if (left_ok && right_ok) return true;
                    hit = strstr(hit + 1, p);
                }
            } else if (strstr(lower_stt, p) != NULL) {
                return true;
            }
        }
        if (!bar) break;
        p = bar + 1;
    }
    return false;
}

static int parse_cn_or_num_choice(const char *stt, int val) {
    if (val < 0 || val > 20) return 0;

    /* Arabic digits with digit-boundary check so "12" never matches "1" or "2" */
    char dig[16];
    snprintf(dig, sizeof(dig), "%d", val);
    size_t dlen = strlen(dig);
    const char *hit = strstr(stt, dig);
    while (hit) {
        bool left_ok = (hit == stt) || !isdigit((unsigned char)hit[-1]);
        bool right_ok = !isdigit((unsigned char)hit[dlen]);
        if (left_ok && right_ok) return 1;
        hit = strstr(hit + 1, dig);
    }

    static const char *CN[21] = {
        "零", "一", "二", "三", "四", "五", "六", "七", "八", "九",
        "十", "十一", "十二", "十三", "十四", "十五", "十六", "十七", "十八", "十九",
        "二十"
    };
    if (strstr(stt, CN[val]) != NULL) return 1;
    if (val == 2 && strstr(stt, "两") != NULL) return 1;
    return 0;
}

static int match_cmp_stt(const McLearnState *ln, const char *stt_text) {
    const char *want = NULL;
    /* Check equality phrases FIRST so "一样大" matches "=" instead of ">" */
    if (strstr(stt_text, "一样大") || strstr(stt_text, "一样") ||
        strstr(stt_text, "相等")   || strstr(stt_text, "等于") ||
        strstr(stt_text, "=")) {
        want = "=";
    } else if (strstr(stt_text, "大于") || strstr(stt_text, ">")) {
        want = ">";
    } else if (strstr(stt_text, "小于") || strstr(stt_text, "<")) {
        want = "<";
    } else if (strstr(stt_text, "大")) {
        want = ">";
    } else if (strstr(stt_text, "小")) {
        want = "<";
    }
    if (!want) return -1;
    for (int i = 0; i < 3; i++) {
        if (strcmp(ln->choices[i], want) == 0) return i;
    }
    return -1;
}

static void build_completed_fill_phrase(const McHanziItem *it, char *out, size_t out_sz) {
    size_t pos = 0;
    for (const char *p = it->fill_tmpl; *p && pos + 1 < out_sz; p++) {
        if (*p == ' ') continue;
        if (*p == '_') {
            size_t clen = strlen(it->ch);
            if (pos + clen < out_sz) {
                memcpy(out + pos, it->ch, clen);
                pos += clen;
            }
        } else {
            out[pos++] = *p;
        }
    }
    out[pos] = '\0';
}

int mc_learn_match_stt(const McAppState *app, const char *stt_text) {
    if (!app || !stt_text || !stt_text[0]) return -1;
    char low[200];
    to_lower_copy(stt_text, low, sizeof(low));

    if (app->screen == MC_SCR_ENGLISH) {
        /* First check if the correct item's phonetic aliases matched */
        int eid = app->learn.eng_item_id;
        if (eid >= 0 && eid < MC_ENG_COUNT) {
            if (match_pipe_aliases(low, MC_ENG_ITEMS[eid].stt_aliases)) {
                return app->learn.correct_slot;
            }
        }
        /* Check all 3 choice strings directly */
        for (int i = 0; i < 3; i++) {
            char cl[24];
            to_lower_copy(app->learn.choices[i], cl, sizeof(cl));
            if (match_pipe_aliases(low, cl)) return i;
        }
    } else if (app->screen == MC_SCR_MATH) {
        if (app->learn.math_op == MC_MATH_OP_CMP) {
            return match_cmp_stt(&app->learn, stt_text);
        }
        /* Prefer exact match for larger two-digit answers first so "十二"/"二十" doesn't match "二"/"十" */
        int best = -1;
        int best_val = -1;
        for (int i = 0; i < 3; i++) {
            int v = atoi(app->learn.choices[i]);
            if (parse_cn_or_num_choice(stt_text, v) && v > best_val) {
                best = i;
                best_val = v;
            }
        }
        return best;
    } else if (app->screen == MC_SCR_HANZI) {
        /* Check full word & completed fill phrase FIRST so saying "大熊猫" matches "熊" even if "猫" is a distractor */
        int hid = app->learn.hanzi_id;
        if (hid >= 0 && hid < MC_HANZI_COUNT) {
            const McHanziItem *it = &MC_HANZI_ITEMS[hid];
            if (it->word[0] && strstr(stt_text, it->word) != NULL) {
                return app->learn.correct_slot;
            }
            char completed[32];
            build_completed_fill_phrase(it, completed, sizeof(completed));
            if (completed[0] && strstr(stt_text, completed) != NULL) {
                return app->learn.correct_slot;
            }
        }
        for (int i = 0; i < 3; i++) {
            if (app->learn.choices[i][0] && strstr(stt_text, app->learn.choices[i]) != NULL) {
                return i;
            }
        }
    }
    return -1;
}
