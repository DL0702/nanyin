# -*- coding: utf-8 -*-
# 双字动词 + 补语 组合候选草稿（先不写入 extra）
import struct, io
from pypinyin import lazy_pinyin
root = r"G:\nysrf"

# 高频双字动词（来自 jieba v 词性高频段 + 日常界面动词人工过滤）
verbs = (
    "发展 工作 进行 知道 开始 成为 研究 生产 决定 生活 认为 活动 需要 管理 组织 建设 形成 出现 发现 影响 发生 包括 使用 教育 要求 建立 参加 提出 组成 增长 表示 改革 进入 运动 举行 提高 提供 完成 准备 增加 获得 旅游 觉得 表现 存在 达到 实行 实现 选举 变化 继续 位于 执行 解决 成立 统一 投资 保护 负责 制定 学习 合作 服务 超过 希望 设计 采用 回来 引起 取得 了解 劳动 控制 受到 比赛 选择 批准 分析 加强 告诉 支持 处理 实施 接受 保持 坚持 说话 改变 看见 开发 出去 报道 独立 注意 采取 喜欢 感到 造成 集中 召开 帮助 行动 保证 结束 介绍 认识 回答 应用 来到 设立 扩大 调整 考虑 联合 拥有 结合 说明 调查 开放 分为 综合 出口 用于 作出 展开 完善 发表 监督 安排 训练 考试 指挥 发布 治疗 反应 找到 宣布 离开 恢复 经营 解释 减少 "
    "打开 关闭 登录 退出 下载 上传 安装 卸载 发送 接收 保存 复制 粘贴 删除 修改 查找 搜索 连接 断开 启动 停止 重启 运行 测试 提交 取消 确认 拒绝 同意 加入 注册 清理 整理 收拾 打扫 检查 复习 预习 练习 阅读 写作 浏览 观看 播放 暂停 录制 拍摄 打印 扫描 充电 开机 关机 等待 尝试 思考 讨论 交流 沟通 分享 收藏 点赞 评论 关注 转发 回复 留言 联系 预约 支付 付款 退款 下单 购买 退货 发货 收货 签收"
).split()
verbs = list(dict.fromkeys(verbs))

zhe = "进行 工作 研究 讨论 考虑 等待 寻找 尝试 思考 坚持 关注 期待 准备 举行 开展 实施 执行 调查 检查 观察 观看 播放 运行 测试 学习 练习 阅读 写作 开发 建设 管理 经营 服务 合作 交流 沟通 处理 解决 调整 发展 变化 生活 复习 浏览 搜索 下载 上传 安装 维护 照顾 陪伴 帮助 支持 保护 监督 训练 治疗 恢复".split()
diao = "删除 关闭 停止 取消 放弃 摆脱 忘记 解决 处理 清理 整理 消灭 消除 消化 消耗 销毁 摧毁 拆除 拆卸 丢弃 忽略 过滤 排除 屏蔽 卸载 移除 替换".split()
dao = "感觉 意识 注意 考虑 接触 了解 体会 体验 学习 领会 领悟 涉及 影响 照顾 回忆 联想 想象 留意 观察 察觉 感受 接收 遭遇 估计 预测 预计".split()
wan = "处理 解决 讨论 研究 检查 测试 准备 打扫 整理 收拾 安装 下载 上传 复习 预习 练习 阅读 浏览 观看 播放 拍摄 打印 扫描 购买 填写 提交 修改 清理 学习 工作".split()
gei = "提交 发送 转发 交付 传递 传达 推荐 介绍 分享 展示 演示 说明 提供 汇报 报告 反馈 分配 退还".split()

suffixes = {
    "le": ("了", verbs),
    "guo": ("过", verbs),
    "zhe": ("着", zhe),
    "diao": ("掉", diao),
    "dao": ("到", dao),
    "wan": ("完", wan),
    "gei": ("给", gei),
}
for k in suffixes:
    suffixes[k] = (suffixes[k][0], list(dict.fromkeys(suffixes[k][1])))

# parse dict/extra for existing words + syllable set
d = open(root + r"\data\dict.bin", "rb").read()
syl, wc, bc = struct.unpack_from("<III", d, 4)
pos = 16
sylls = []
for i in range(syl):
    l = d[pos]; pos += 1
    sylls.append(d[pos:pos + l].decode("ascii")); pos += l
sylset = set(sylls)
t2s = {}
for line in io.open(root + r"\data\t2s.txt", encoding="utf-8"):
    if line.startswith("#") or not line.strip(): continue
    p = line.rstrip("\r\n").split("\t")
    if len(p) >= 2 and len(p[0]) == 1: t2s[p[0]] = p[1][0]
simp = lambda s: "".join(t2s.get(c, c) for c in s)
ours = set()
for i in range(wc):
    tl = struct.unpack_from("<H", d, pos)[0]; pos += 2
    t = d[pos:pos + 2 * tl].decode("utf-16-le"); pos += 2 * tl
    sc = d[pos]; pos += 1 + 2 * sc + 4
    ours.add(simp(t))
for line in io.open(root + r"\data\extra.txt", encoding="utf-8"):
    if not line.strip() or line.startswith("#"): continue
    ours.add(simp(line.split("\t")[0].strip()))

def py_of(w):
    p = lazy_pinyin(w)
    if len(p) != len(w): return None
    for s in p:
        if s not in sylset: return None
    return " ".join(p)

bad_syl = set(); missing = []
for k, (suf, vs) in suffixes.items():
    for v in vs:
        if v == suf: continue
        p = py_of(v)
        if p is None: bad_syl.add(v); continue
        w = v + suf
        if w in ours: continue
        missing.append((k, v, w, p + " " + k))
seen = set(); uniq = []
for m in missing:
    if (m[2], m[3]) in seen: continue
    seen.add((m[2], m[3])); uniq.append(m)
missing = uniq
from collections import Counter
print("verbs", len(verbs), "bad_syl", sorted(bad_syl)[:30])
print("missing", len(missing), Counter(m[0] for m in missing))
for k in suffixes:
    arr = [m for m in missing if m[0] == k]
    print("\n%s %d:" % (k, len(arr)))
    print("  " + " ".join(m[2] + "/" + m[3].replace(" ", "") for m in arr[:200]))
DROP = {"位于了","位于过","认为了","用于了","用于过","分为过"}
missing = [m for m in missing if m[2] not in DROP]
with io.open(r"G:\nysrf-fix-backup\verb2_suffix_candidates.tsv", "w", encoding="utf-8") as f:
    for k, v, w, p in missing: f.write(w + "\t" + p + "\t100\n")

