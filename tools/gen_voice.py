#!/usr/bin/env python3
"""Generate all 24 kHz mono 16-bit PCM voice prompts for Pocket-E1.

Zero paid API keys required:
  - Default engine `edge`: free Microsoft Edge neural TTS (`pip install edge-tts`)
  - Offline engine `macos`: built-in macOS `say` + `afconvert`/`ffmpeg`
  - Optional engine `openai`: OpenAI-compatible `/v1/audio/speech` via `OPENAI_API_KEY`

Usage:
  python3 tools/gen_voice.py                    # Generate missing WAVs with edge-tts
  python3 tools/gen_voice.py --engine macos     # 100% offline generation on macOS
  python3 tools/gen_voice.py --list             # Print all voice IDs and count
  python3 tools/gen_voice.py --only v_welcome,v_mob_00 --force
"""

from __future__ import annotations

import argparse
import asyncio
import json
import os
import shutil
import subprocess
import sys
import tempfile
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT_DIR = ROOT / "assets" / "voice"

# (filename, spoken_text, lang)  lang: "zh" or "en"
VOICES: list[tuple[str, str, str]] = [
    # ---- Core UI & Navigation ----
    ("v_welcome.wav", "你好呀，欢迎来到口袋奇兽世界！", "zh"),
    ("v_home.wav", "回到主界面啦！", "zh"),
    ("v_offline.wav", "当前没有连接网络，可以先玩离线模式哦。", "zh"),
    ("v_locked.wav", "这只奇兽还没有解锁，快去孵化收集吧！", "zh"),
    ("v_too_quiet.wav", "声音太小啦，大声一点再来试一次吧！", "zh"),
    ("v_hatching.wav", "声音收到啦，奇兽蛋正在用力孵化中！", "zh"),
    ("v_shiny.wav", "哇塞！竟然孵出了超稀有的闪光奇兽！", "zh"),
    ("v_parent_gate.wav", "已进入家长与系统设置。", "zh"),

    # ---- App Mode Announcements ----
    ("v_mode_hatch.wav", "声音孵蛋模式，对着麦克风发出声音吧！", "zh"),
    ("v_mode_dex.wav", "奇兽图鉴，看看你已经收集了多少小伙伴！", "zh"),
    ("v_mode_ai.wav", "AI 伙伴已就位，点按屏幕跟我聊天吧！", "zh"),
    ("v_ai_hint.wav", "按住说话，或者点一下大按钮，想问什么都可以哦！", "zh"),
    ("v_mode_fly.wav", "声控飞飞，用声音控制小鸟穿过云柱吧！", "zh"),
    ("v_mode_eng.wav", "自然拼读小课堂，跟着读字母和单词吧！", "zh"),
    ("v_mode_math.wav", "趣味口算闯关，开动小脑筋算一算！", "zh"),
    ("v_mode_hanzi.wav", "汉字寻宝，听声音找出对应的汉字！", "zh"),
    ("v_mode_note.wav", "像素节拍器，点按方块创作你的旋律！", "zh"),
    ("v_mode_woodfish.wav", "电子木鱼与钵声，敲一敲放松心情吧！", "zh"),
    ("v_mode_island.wav", "海岛露营，出发去探索你的专属小岛吧！", "zh"),
    ("v_mode_radio.wav", "网络电台与本地音乐，选一首喜欢的听听吧！", "zh"),
    ("v_mode_story.wav", "故事与侦探推理剧场，今天想听哪一集呢？", "zh"),
    ("v_mode_radar.wav", "八麦克风声波雷达，看看声音是从哪个方向来的！", "zh"),
    ("v_mode_settings.wav", "系统设置与工具箱。", "zh"),
    ("v_story_empty.wav", "故事目录还是空的，可以把音频文件放到存储卡的故事文件夹里哦。", "zh"),

    # ---- Hatch Encouragement & Milestones ----
    ("v_hatch_encourage_1.wav", "再试试不一样的声音，也许会孵出新伙伴哦！", "zh"),
    ("v_hatch_encourage_2.wav", "拍拍手或者哼一段小调，奇兽蛋最喜欢热闹啦！", "zh"),
    ("v_hatch_encourage_3.wav", "声音越有特色，越容易吸引稀有奇兽呢！", "zh"),
    ("v_hatch_encourage_4.wav", "太棒啦，继续收集不同世界的奇兽吧！", "zh"),
    ("v_world_done_0.wav", "恭喜你！森林谷的全部十二只奇兽都已经收集齐啦！", "zh"),
    ("v_world_done_1.wav", "太厉害啦！深海湾的全部十二只奇兽都点亮啦！", "zh"),
    ("v_world_done_2.wav", "奇迹达成！星穹界的全部十二只奇兽都归你啦！", "zh"),
    ("v_all_done.wav", "终极大满贯！三个世界共三十六只奇兽全部收集完成，你是真正的奇兽大师！", "zh"),

    # ---- Echo Stealth & 8-Mic Radar ----
    ("v_stealth_enter.wav", "回声躲猫猫开始！保持安静坚持十五秒，别惊动回声哨兵哦！", "zh"),
    ("v_stealth_hit.wav", "嘘，声音太大被听见啦，快轻一点！", "zh"),
    ("v_stealth_alert.wav", "哎呀，回声哨兵发现你啦，再来挑战一次吧！", "zh"),
    ("v_stealth_win.wav", "太厉害了，安静挑战成功！你赢得了回声哨兵的认可！", "zh"),
    ("v_dir_front.wav", "声音在正前方！", "zh"),
    ("v_dir_right.wav", "声音在右边！", "zh"),
    ("v_dir_back.wav", "声音在后方！", "zh"),
    ("v_dir_left.wav", "声音在左边！", "zh"),

    # ---- Flyer Skin Unlocks ----
    ("v_unlock_skin1.wav", "哇！解锁新皮肤，火箭小鸡登场！", "zh"),
    ("v_unlock_skin2.wav", "太酷啦！解锁新皮肤，飞翼小龙展翅高飞！", "zh"),
    ("v_unlock_skin3.wav", "传说级皮肤解锁！紫晶飞龙加入飞行战队！", "zh"),

    # ---- Bluetooth & Cloud Sync ----
    ("v_bt_on.wav", "蓝牙音频已开启，正在搜索附近的音箱和耳机。", "zh"),
    ("v_bt_connected.wav", "蓝牙连接成功，声音已切换到蓝牙设备！", "zh"),
    ("v_cloud_ok.wav", "云端同步完成，存档已经安全备份好啦！", "zh"),
    ("v_cloud_restored.wav", "云端存档恢复成功，欢迎回来！", "zh"),

    # ---- Learning General & Math ----
    ("v_learn_ok1.wav", "答对啦，真棒！", "zh"),
    ("v_learn_ok2.wav", "完全正确，太聪明啦！", "zh"),
    ("v_learn_ok3.wav", "厉害厉害，一口答对！", "zh"),
    ("v_learn_retry.wav", "差一点点哦，再仔细想一想吧！", "zh"),
    ("v_learn_star_pet.wav", "收获学习星星，还帮小宠物赢得了美味零食！", "zh"),
    ("v_eng_unlock.wav", "恭喜升级，解锁了新的自然拼读关卡！", "zh"),
    ("v_hz_fill_mode.wav", "汉字组词填空模式，看看空缺的是哪个字吧！", "zh"),
    ("v_math_add.wav", "十以内加法挑战！", "zh"),
    ("v_math_sub.wav", "十以内减法挑战！", "zh"),
    ("v_math_add20.wav", "二十以内进位加法！", "zh"),
    ("v_math_sub20.wav", "二十以内退位减法！", "zh"),
    ("v_math_cmp.wav", "比比看哪边更大，还是两边一样大！", "zh"),
    ("v_math_seq.wav", "找规律填数字，下一个数是多少呢？", "zh"),
    ("v_math_mul.wav", "乘法小能手，算算一共有多少！", "zh"),
    ("v_math_div.wav", "公平分一分，每人能分到几个呢？", "zh"),
    ("v_math_story.wav", "听一听数学小故事，算出答案吧！", "zh"),

    # ---- 36 Original Creatures (v_mob_00 .. v_mob_35) ----
    ("v_mob_00.wav", "苔原石像！身披青苔的森林守护巨人！", "zh"),
    ("v_mob_01.wav", "传说降临！紫晶飞龙展开星穹之翼！", "zh"),
    ("v_mob_02.wav", "橡果旅人！戴着橡果帽子的森林冒险家！", "zh"),
    ("v_mob_03.wav", "粉粉小猪！圆滚滚最爱在草地打滚啦！", "zh"),
    ("v_mob_04.wav", "花斑奶牛！哞哞叫的牧场好朋友！", "zh"),
    ("v_mob_05.wav", "云朵绵羊！毛茸茸软绵绵像朵白云！", "zh"),
    ("v_mob_06.wav", "火花芽！头顶蹦跳着金色小火花！", "zh"),
    ("v_mob_07.wav", "星夜影灵！悄悄藏在星光里的神秘小家伙！", "zh"),
    ("v_mob_08.wav", "七彩鹦鹉！最喜欢模仿各种有趣的声音！", "zh"),
    ("v_mob_09.wav", "音符精灵！跟着旋律在空中轻轻跳舞！", "zh"),
    ("v_mob_10.wav", "水泡龙！噗噜噗噜吐出透明的小水泡！", "zh"),
    ("v_mob_11.wav", "灰灰小狼！机敏勇敢的林间巡逻员！", "zh"),
    ("v_mob_12.wav", "机灵小狐！摇着蓬松大尾巴的聪明朋友！", "zh"),
    ("v_mob_13.wav", "竹林熊猫！抱着嫩竹笋的黑白小可爱！", "zh"),
    ("v_mob_14.wav", "炽焰火灵！燃烧着温暖光芒的火焰精灵！", "zh"),
    ("v_mob_15.wav", "弹跳果冻！duang duang 弹来弹去真开心！", "zh"),
    ("v_mob_16.wav", "传说现身！回声哨兵能听见最细微的声波！", "zh"),
    ("v_mob_17.wav", "暖阳小鸡！叽叽喳喳带来阳光好心情！", "zh"),
    ("v_mob_18.wav", "发条机甲！咔哒咔哒准时运转的蒸汽伙伴！", "zh"),
    ("v_mob_19.wav", "白骨骑士！虽然咔嗒作响却充满勇气！", "zh"),
    ("v_mob_20.wav", "织梦小蛛！用星光丝线编织美梦的小工匠！", "zh"),
    ("v_mob_21.wav", "云朵精灵！乘着清风在蓝天自由漂浮！", "zh"),
    ("v_mob_22.wav", "雪球雪人！系着红围巾不怕冷的冬日伙伴！", "zh"),
    ("v_mob_23.wav", "嗡嗡蜜蜂！勤劳采蜜的花海小精灵！", "zh"),
    ("v_mob_24.wav", "荷叶青蛙！呱呱歌唱的池塘跳高冠军！", "zh"),
    ("v_mob_25.wav", "海浪海豚！跃出海面的聪明冲浪手！", "zh"),
    ("v_mob_26.wav", "雪白熊宝！厚厚绒毛的极地暖心大熊！", "zh"),
    ("v_mob_27.wav", "雪山小羊！在云端山峰轻松攀爬！", "zh"),
    ("v_mob_28.wav", "橘子小猫！喵呜一声就想晒太阳打盹！", "zh"),
    ("v_mob_29.wav", "珊瑚海龟！背着五彩珊瑚壳漫游大海！", "zh"),
    ("v_mob_30.wav", "发光水母！在深海里亮起梦幻的青色荧光！", "zh"),
    ("v_mob_31.wav", "灯笼鱼！提着小灯笼照亮漆黑海底！", "zh"),
    ("v_mob_32.wav", "刺球河豚！一受惊就会鼓成圆圆的小气球！", "zh"),
    ("v_mob_33.wav", "冰晶企鹅！摇摇摆摆滑冰最拿手啦！", "zh"),
    ("v_mob_34.wav", "深海传说！蓝鲸宝宝唱出悠扬的海洋之歌！", "zh"),
    ("v_mob_35.wav", "银河传说！星际飞碟闪耀着七彩极光降临啦！", "zh"),

    # ---- 6 Original Virtual Pets & Pet Lifecycle ----
    ("v_pet_sp_0.wav", "这是暖暖蛋里的小黄鸡，爱唱歌也爱戴小草帽！", "zh"),
    ("v_pet_sp_1.wav", "这是软乎乎的粉圆团，最喜欢吃甜点和打滚！", "zh"),
    ("v_pet_sp_2.wav", "这是充满活力的小恐龙，长大后帅气极啦！", "zh"),
    ("v_pet_sp_3.wav", "这是聪明可爱的小赤狐，戴着围巾陪你探险！", "zh"),
    ("v_pet_sp_4.wav", "这是清凉活泼的水泡龙，头顶彩鳍会闪闪发光！", "zh"),
    ("v_pet_sp_5.wav", "这是来自星空的星宝宝，每天带着星光守护你！", "zh"),
    ("v_pet_egg_new.wav", "领养了一颗新宠物蛋！快轻轻拍拍它帮忙孵化吧！", "zh"),
    ("v_pet_egg_tap.wav", "蛋壳晃动啦，小宝贝快要出来啦！", "zh"),
    ("v_pet_hatch.wav", "咔嚓！小宠物破壳而出啦，快好好照顾它吧！", "zh"),
    ("v_pet_feed_ok.wav", "啊呜啊呜，吃得真香，肚子饱饱啦！", "zh"),
    ("v_pet_feed_treat.wav", "哇，是超美味的奖励大餐，小宠物乐开花啦！", "zh"),
    ("v_pet_clean_ok.wav", "冲个泡泡澡，变得干干净净香喷喷啦！", "zh"),
    ("v_pet_play_fun.wav", "一起做游戏太开心啦，心情值满满！", "zh"),
    ("v_pet_pet_happy.wav", "摸摸小脑袋，小宠物舒服得眯起眼睛啦！", "zh"),
    ("v_pet_heal_ok.wav", "乖乖吃药休息，小宠物恢复精神啦！", "zh"),
    ("v_pet_grow.wav", "哇塞！小宠物长大进入新阶段啦，变漂亮了呢！", "zh"),
    ("v_pet_adult.wav", "恭喜你把小宠物养到了完全体，纪念相册点亮啦！", "zh"),
    ("v_pet_angry.wav", "呜呜，小宠物有点饿或者有点闷，快哄哄它吧！", "zh"),
    ("v_pet_sick.wav", "哎呀，小宠物不太舒服发蔫了，快给它治病吧！", "zh"),
    ("v_pet_sleep.wav", "夜深啦，小宠物盖好小被子甜甜睡着了。", "zh"),
    ("v_pet_runaway.wav", "小宠物背着小包袱出去散心啦，去学习答对三道题就能请它回家哦！", "zh"),
    ("v_pet_runaway_hint.wav", "去英文、口算或汉字里答对三道题，就能把小宠物接回来哦！", "zh"),
    ("v_pet_rescue_step.wav", "太棒啦，小宠物听见你的呼唤，又走近了一步！", "zh"),
    ("v_pet_rescued.wav", "欢迎回家！小宠物开心地扑进你怀里啦！", "zh"),
    ("v_pet_need_study.wav", "零食盒空啦，去学习赚星星就能获得宠物零食哦！", "zh"),
    ("v_pet_study_treat.wav", "学习奖励到账！获得了一份宠物美味零食！", "zh"),
    ("v_pet_vacation_on.wav", "托管度假模式已开启，小宠物会在海边安心休息不会生病哦。", "zh"),
    ("v_pet_vacation_off.wav", "度假结束，小宠物精神满满地回来陪你啦！", "zh"),

    # ---- 2D Island Camping ----
    ("v_island_start_surv.wav", "荒岛生存模式开启！采集木头、生起篝火、造出木筏吧！", "zh"),
    ("v_island_start_build.wav", "悠闲建造模式开启！不用担心饥饿，自由探索建造你的海岛！", "zh"),
    ("v_island_fish_go.wav", "甩出鱼竿啦，等指针进绿色区域马上点屏幕收竿！", "zh"),
    ("v_island_fish_ok.wav", "漂亮！钓到一条活蹦乱跳的大海鱼！", "zh"),
    ("v_island_crab_go.wav", "发现海滩螃蟹！看准绿色区域快抓！", "zh"),
    ("v_island_crab_ok.wav", "耶！成功抓到一只红彤彤的大螃蟹！", "zh"),
    ("v_island_catch_miss.wav", "哎呀差一点点就抓到了，再来一次吧！", "zh"),
    ("v_island_fire_on.wav", "噼啪！营地篝火点亮啦，海岛暖洋洋的！", "zh"),
    ("v_island_cook_ok.wav", "香喷喷的烤海鲜出炉啦，快尝一口吧！", "zh"),
    ("v_island_eat_good.wav", "好好吃呀，体力瞬间恢复啦！", "zh"),
    ("v_island_drink.wav", "喝了一口清甜的溪水，瞬间解渴啦！", "zh"),
    ("v_island_build_shelter.wav", "避雨棚搭好啦，下雨天也能安稳休息！", "zh"),
    ("v_island_build_cabin.wav", "海景小木屋升级完成，真温馨呀！", "zh"),
    ("v_island_sleep.wav", "在海浪声里美美睡了一觉，新的一天开始啦！", "zh"),
    ("v_island_sleep_out.wav", "太累啦就地打了个盹，醒来记得吃点东西补充体力哦。", "zh"),
    ("v_island_raft_win.wav", "大木筏造好啦！扬帆起航，海岛探险大胜利！", "zh"),
    ("v_island_treasure.wav", "挖到闪闪发光的海岛宝箱啦！", "zh"),
    ("v_island_airdrop.wav", "学习补给空投降落海岛，快去打开看看吧！", "zh"),
    ("v_island_call_airdrop.wav", "去学习答对三道题，就能召唤海岛物资空投哦！", "zh"),
    ("v_island_hungry.wav", "肚子咕噜噜叫啦，快找点椰子或烤鱼吃吧！", "zh"),
    ("v_island_thirsty.wav", "有点口渴啦，去小溪边喝口水或者摇椰子吧！", "zh"),
    ("v_island_rain.wav", "海岛下起小雨啦，记得躲进木屋或者生火取暖哦！", "zh"),
    ("v_island_new_day.wav", "太阳升起啦，小岛迎来了晴朗的新一天！", "zh"),
    ("v_island_new_map.wav", "发现了一座全新的神秘小岛，准备登岛探索吧！", "zh"),

    # ---- 10 Original Science & Logic Detective Mini-Cases ----
    ("v_det_miss.wav", "嗯，好像不是这个答案哦，再听听线索仔细推理一下吧！", "zh"),
    ("v_det_1a.wav", "案件一，消失的红宝石。展厅的红宝石不见了，门窗都锁得好好的，只有高高的通风口留下一根彩色的羽毛。请问是谁拿走了亮晶晶的宝石？", "zh"),
    ("v_det_1b.wav", "推理正确！七彩鹦鹉会飞，能穿过高处的通风口，而且它最喜欢亮晶晶的小宝贝！", "zh"),
    ("v_det_2a.wav", "案件二，深夜的蓝脚印。厨房里的苹果少了一半，地上留着发光的蓝色音符脚印和半个苹果核。是谁半夜唱着歌来吃夜宵啦？", "zh"),
    ("v_det_2b.wav", "真聪明！就是爱唱歌的音符精灵，它路过的地方会飘落蓝色音符！", "zh"),
    ("v_det_3a.wav", "案件三，阁楼里的叮当声。半夜阁楼传来清脆的叮当声，大家以为有神秘来客，推门一看原来窗户没关，大风正呼呼吹进来。声音是谁发出的？", "zh"),
    ("v_det_3b.wav", "答对啦！大风吹动了窗边挂着的小风铃，才发出叮叮当当的脆响！", "zh"),
    ("v_det_4a.wav", "案件四，失踪的草莓蛋糕。野餐桌上的蛋糕少了一大块，盘子边洒着甜甜的蜂蜜，还有扑棱棱飞走的细小翅膀声。谁偷吃了蛋糕？", "zh"),
    ("v_det_4b.wav", "破案成功！就是嗡嗡蜜蜂，它最爱甜食，还留下了香甜的蜂蜜线索！", "zh"),
    ("v_det_5a.wav", "案件五，灯塔里的荧光。夜晚灯塔走廊泛起淡淡的青色微光，地面湿漉漉的，还漂浮着几个青色水泡。是谁来参观灯塔了？", "zh"),
    ("v_det_5b.wav", "完全正确！发光水母自带青色生物荧光，还带来了海边的水泡！", "zh"),
    ("v_det_6a.wav", "案件六，草地上的暖脚印。清晨的露水把草坪打湿了，但有一串脚印周围干干爽爽，摸起来暖呼呼的，旁边还有一点点小火星。是谁走过这里？", "zh"),
    ("v_det_6b.wav", "太厉害啦！炽焰火灵走过的地方暖暖的，把清晨的露水都烘干啦！", "zh"),
    ("v_det_7a.wav", "案件七，会转圈的齿轮。工作台上的小工具被摆得整整齐齐，桌角掉落了一枚黄铜齿轮，还传来发条咔哒咔哒的规律声音。是谁帮了忙？", "zh"),
    ("v_det_7b.wav", "推理满分！发条机甲最讲秩序，走起路来会发出咔哒咔哒的发条声！", "zh"),
    ("v_det_8a.wav", "案件八，竹笋失踪之谜。院子里刚采的新鲜竹笋只剩下一堆笋壳，旁边有圆圆的大黑脚印，竹林树下还传来香甜的呼噜声。是谁干的？", "zh"),
    ("v_det_8b.wav", "哈哈答对啦！竹林熊猫最爱吃嫩竹笋，吃饱就在树下打呼噜啦！", "zh"),
    ("v_det_9a.wav", "案件九，消失的冰块雕像。早上院子里雕了一座漂亮的小冰马，中午回来时雕像不见了，地上只剩下一大滩清水，大太阳晒了一上午。雕像去哪了？", "zh"),
    ("v_det_9b.wav", "科学小达人！冰块在太阳照射下受热融化，变成水啦！", "zh"),
    ("v_det_10a.wav", "案件十，深海里的亮光。潜水艇开到漆黑的海底，窗外突然飘过一盏一闪一闪的温暖小灯笼，正慢慢游动呢。那是什么海洋生物？", "zh"),
    ("v_det_10b.wav", "答对啦！深海灯笼鱼头顶有发光的小灯笼，能在漆黑海底照亮前路！", "zh"),
]

# ---- 56 English Phonics items (letters + CVC words) ----
ENG_LETTERS = [
    ("a", "a, a, apple"), ("b", "b, b, ball"), ("c", "c, c, cat"), ("d", "d, d, dog"),
    ("e", "e, e, egg"), ("f", "f, f, fish"), ("g", "g, g, goat"), ("h", "h, h, hat"),
    ("i", "i, i, igloo"), ("j", "j, j, jam"), ("k", "k, k, kite"), ("l", "l, l, lion"),
    ("m", "m, m, mama"), ("n", "n, n, nest"), ("o", "o, o, octopus"), ("p", "p, p, pig"),
    ("q", "q, q, queen"), ("r", "r, r, rabbit"), ("s", "s, s, sun"), ("t", "t, t, tiger"),
    ("u", "u, u, umbrella"), ("v", "v, v, van"), ("w", "w, w, wind"), ("x", "x, x, box"),
    ("y", "y, y, yellow"), ("z", "z, z, zebra"),
]
for ch, phrase in ENG_LETTERS:
    VOICES.append((f"v_eng_{ch}.wav", phrase, "en"))

ENG_WORDS = [
    "at", "bat", "bed", "big", "box", "bug", "bus", "cat", "cup", "dog",
    "egg", "fox", "hat", "hen", "hop", "jam", "map", "mat", "pat", "pig",
    "pin", "red", "run", "sat", "sit", "sun", "tap", "van", "web", "zip",
]
for w in ENG_WORDS:
    spelled = ", ".join(list(w))
    VOICES.append((f"v_eng_w_{w}.wav", f"{spelled}. {w}! {w}!", "en"))

# ---- 84 Hanzi items (v_hz_00 .. v_hz_83, matching MC_HANZI_ITEMS in src/mc_learn.c) ----
HANZI_PROMPTS = [
    ("火", "火焰"), ("水", "水花"), ("电", "闪电"), ("风", "大风"), ("雨", "下雨"), ("雪", "白雪"),
    ("云", "白云"), ("星", "星星"), ("龙", "紫晶飞龙"), ("鱼", "小金鱼"), ("鸟", "小飞鸟"), ("猫", "小橘猫"),
    ("狼", "小灰狼"), ("狐", "小狐狸"), ("蜂", "小蜜蜂"), ("熊", "大熊猫"), ("森", "大森林"), ("石", "大石头"),
    ("金", "大金块"), ("光", "太阳光"), ("剑", "宝石剑"), ("盾", "大盾牌"), ("飞", "飞起来"), ("跳", "跳一跳"),
    ("山", "高山"), ("川", "山川"), ("海", "大海"), ("月", "月亮"), ("日", "红日"), ("木", "木头"),
    ("林", "树林"), ("草", "小草"), ("花", "鲜花"), ("树", "大树"), ("羊", "小绵羊"), ("牛", "大奶牛"),
    ("马", "小白马"), ("猪", "粉小猪"), ("鸡", "小公鸡"), ("狗", "小花狗"), ("虫", "毛毛虫"), ("龟", "珊瑚海龟"),
    ("兔", "小白兔"), ("猴", "小猴子"), ("红", "大红花"), ("黄", "金黄色"), ("蓝", "蓝天空"), ("绿", "绿树叶"),
    ("白", "白雪花"), ("黑", "黑夜晚"), ("大", "大象"), ("小", "小蚂蚁"), ("多", "好多星"), ("少", "很少"),
    ("上", "上楼梯"), ("下", "下雪啦"), ("左", "左手"), ("右", "右手"), ("中", "中间"), ("前", "前面"),
    ("后", "后面"), ("天", "蓝天"), ("地", "大地"), ("人", "超人"), ("口", "张大口"), ("手", "小手"),
    ("足", "足球"), ("目", "目光"), ("耳", "耳朵"), ("心", "开心"), ("家", "回家"), ("门", "大门"),
    ("车", "汽车"), ("船", "小帆船"), ("书", "故事书"), ("画", "画画"), ("歌", "唱歌"), ("笑", "哈哈笑"),
    ("跑", "快快跑"), ("看", "看一看"), ("听", "听故事"), ("吃", "吃苹果"), ("玩", "玩游戏"), ("友", "好朋友"),
]
for idx, (ch, word) in enumerate(HANZI_PROMPTS):
    VOICES.append((f"v_hz_{idx:02d}.wav", f"{ch}，{word}的{ch}。", "zh"))


def to_24k_mono_wav(src_path: Path, dst_path: Path) -> None:
    """Convert any audio file into E1-native 24 kHz mono 16-bit PCM WAV."""
    dst_path.parent.mkdir(parents=True, exist_ok=True)
    tmp_out = dst_path.with_suffix(".tmp.wav")
    if shutil.which("ffmpeg"):
        cmd = [
            "ffmpeg", "-y", "-loglevel", "error", "-i", str(src_path),
            "-ar", "24000", "-ac", "1", "-c:a", "pcm_s16le",
            "-bitexact", "-map_metadata", "-1", str(tmp_out),
        ]
        subprocess.run(cmd, check=True)
    elif sys.platform == "darwin" and shutil.which("afconvert"):
        cmd = [
            "afconvert", "-f", "WAVE", "-d", "LEI16@24000", "-c", "1",
            str(src_path), str(tmp_out),
        ]
        subprocess.run(cmd, check=True)
    else:
        raise RuntimeError("Need `ffmpeg` (or `afconvert` on macOS) to convert TTS audio to 24 kHz WAV")
    tmp_out.replace(dst_path)


async def synth_edge(items: list[tuple[str, str, str]], out_dir: Path,
                     zh_voice: str, en_voice: str, jobs: int) -> None:
    try:
        import edge_tts  # type: ignore
    except ImportError:
        sys.exit("Missing `edge-tts`. Install with: pip install edge-tts  (or run with --engine macos)")

    sem = asyncio.Semaphore(max(1, jobs))
    done = 0

    async def one(fname: str, text: str, lang: str) -> None:
        nonlocal done
        voice = en_voice if lang == "en" else zh_voice
        async with sem:
            with tempfile.TemporaryDirectory() as td:
                mp3 = Path(td) / "out.mp3"
                comm = edge_tts.Communicate(text, voice=voice, rate="+0%")
                await comm.save(str(mp3))
                to_24k_mono_wav(mp3, out_dir / fname)
        done += 1
        if done % 20 == 0 or done == len(items):
            print(f"[edge] {done}/{len(items)} ({fname})")

    await asyncio.gather(*(one(f, t, l) for f, t, l in items))


def synth_macos(items: list[tuple[str, str, str]], out_dir: Path,
                zh_voice: str, en_voice: str) -> None:
    if sys.platform != "darwin" or not shutil.which("say"):
        sys.exit("`--engine macos` requires macOS with the built-in `say` command.")
    for i, (fname, text, lang) in enumerate(items, 1):
        voice = en_voice if lang == "en" else zh_voice
        with tempfile.TemporaryDirectory() as td:
            aiff = Path(td) / "out.aiff"
            subprocess.run(["say", "-v", voice, "-o", str(aiff), text], check=True)
            to_24k_mono_wav(aiff, out_dir / fname)
        if i % 20 == 0 or i == len(items):
            print(f"[macos] {i}/{len(items)} ({fname})")


def synth_openai(items: list[tuple[str, str, str]], out_dir: Path) -> None:
    api_key = os.environ.get("OPENAI_API_KEY", "").strip()
    if not api_key:
        sys.exit("`--engine openai` requires OPENAI_API_KEY in environment.")
    base_url = os.environ.get("OPENAI_BASE_URL", "https://api.openai.com/v1").rstrip("/")
    model = os.environ.get("OPENAI_TTS_MODEL", "tts-1")
    voice = os.environ.get("OPENAI_TTS_VOICE", "nova")
    url = f"{base_url}/audio/speech"

    for i, (fname, text, _lang) in enumerate(items, 1):
        payload = json.dumps({
            "model": model,
            "voice": voice,
            "input": text,
            "response_format": "wav",
        }).encode("utf-8")
        req = urllib.request.Request(
            url, data=payload,
            headers={"Authorization": f"Bearer {api_key}", "Content-Type": "application/json"},
            method="POST",
        )
        with tempfile.TemporaryDirectory() as td:
            raw_wav = Path(td) / "raw.wav"
            with urllib.request.urlopen(req, timeout=30) as resp:
                raw_wav.write_bytes(resp.read())
            to_24k_mono_wav(raw_wav, out_dir / fname)
        if i % 10 == 0 or i == len(items):
            print(f"[openai] {i}/{len(items)} ({fname})")


def main() -> None:
    ap = argparse.ArgumentParser(description="Generate Pocket-E1 24 kHz mono WAV voice pack")
    ap.add_argument("--engine", choices=["edge", "macos", "openai"], default="edge",
                    help="TTS engine (default: edge)")
    ap.add_argument("--out", type=Path, default=OUT_DIR, help="Output directory")
    ap.add_argument("--zh-voice", default=None, help="Override Chinese voice name")
    ap.add_argument("--en-voice", default=None, help="Override English voice name")
    ap.add_argument("--only", default="", help="Comma-separated filenames or stems to generate")
    ap.add_argument("--jobs", type=int, default=4, help="Concurrent jobs for edge-tts")
    ap.add_argument("--force", action="store_true", help="Overwrite existing WAV files")
    ap.add_argument("--list", action="store_true", help="List all voice entries and exit")
    args = ap.parse_args()

    if args.list:
        for fname, text, lang in VOICES:
            print(f"{fname:28s} [{lang}] {text}")
        print(f"Total: {len(VOICES)} voices")
        return

    wanted = {x.strip() for x in args.only.split(",") if x.strip()} if args.only else None
    todo: list[tuple[str, str, str]] = []
    for fname, text, lang in VOICES:
        stem = fname[:-4] if fname.endswith(".wav") else fname
        if wanted is not None and fname not in wanted and stem not in wanted:
            continue
        if not args.force and (args.out / fname).exists() and (args.out / fname).stat().st_size > 44:
            continue
        todo.append((fname, text, lang))

    if not todo:
        print(f"[+] All requested voices already exist in {args.out} ({len(VOICES)} total). Use --force to overwrite.")
        return

    print(f"[*] Generating {len(todo)}/{len(VOICES)} voice WAVs into {args.out} using engine={args.engine} ...")
    args.out.mkdir(parents=True, exist_ok=True)
    if args.engine == "edge":
        zh = args.zh_voice or "zh-CN-XiaoxiaoNeural"
        en = args.en_voice or "en-US-JennyNeural"
        asyncio.run(synth_edge(todo, args.out, zh, en, args.jobs))
    elif args.engine == "macos":
        zh = args.zh_voice or "Tingting"
        en = args.en_voice or "Samantha"
        synth_macos(todo, args.out, zh, en)
    else:
        synth_openai(todo, args.out)
    print(f"[+] Done! Generated {len(todo)} voice files in {args.out}")


if __name__ == "__main__":
    main()
