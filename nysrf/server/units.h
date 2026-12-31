#pragma once
//
// 单位换算（查询时算的动态候选）。
//
// 触发方式：输入末尾是"单位名"的音节序列，前面（可选）是数字音节。
//   yimi / yi mi       -> 1米 = 100厘米 = 3.2808英尺
//   liangmi / liang mi -> 2米 = 200厘米 = 6.5617英尺
//   limi / li mi       -> 1厘米 = 0.01米 = 0.3937英寸
//   wubai ke / wubaike -> 500克 = 0.5千克 = 1斤
// 之所以用拼音而不是数字：引擎的组合串里只有字母（VK_0..VK_9 直接放行，不进 raw）。
//
#include <string>
#include <vector>

namespace unitconv {

enum Dim { D_LEN = 0, D_MASS, D_VOL, D_AREA, D_DATA, D_TIME };

struct Unit {
  const wchar_t* syl;  // 音节串（空格分隔）
  const wchar_t* name; // 显示名
  int dim;
  double base; // 换算到该维度的基准单位（米 / 克 / 升 / 平方米 / 字节 / 秒）
};

// 支持的单位。同一维度内 base 必须同基准，否则换算出错。
inline const Unit* Units(size_t& n) {
  static const Unit kU[] = {
      // 长度（基准：米）
      {L"hao mi", L"毫米", D_LEN, 0.001},
      {L"li mi", L"厘米", D_LEN, 0.01},
      {L"fen mi", L"分米", D_LEN, 0.1},
      {L"mi", L"米", D_LEN, 1.0},
      {L"gong li", L"公里", D_LEN, 1000.0},
      {L"qian mi", L"千米", D_LEN, 1000.0},
      {L"ying cun", L"英寸", D_LEN, 0.0254},
      {L"ying chi", L"英尺", D_LEN, 0.3048},
      {L"ying li", L"英里", D_LEN, 1609.344},
      {L"ma", L"码", D_LEN, 0.9144},
      // 市制长度（1 尺 = 1/3 米，1 里 = 500 米）
      {L"chi", L"尺", D_LEN, 0.3333333333},
      {L"cun", L"寸", D_LEN, 0.0333333333},
      {L"zhang", L"丈", D_LEN, 3.3333333333},
      {L"li", L"里", D_LEN, 500.0},
      {L"hai li", L"海里", D_LEN, 1852.0},
      // 质量（基准：克）
      {L"hao ke", L"毫克", D_MASS, 0.001},
      {L"ke", L"克", D_MASS, 1.0},
      {L"gong jin", L"公斤", D_MASS, 1000.0},
      {L"qian ke", L"千克", D_MASS, 1000.0},
      {L"jin", L"斤", D_MASS, 500.0},
      {L"dun", L"吨", D_MASS, 1000000.0},
      {L"bang", L"磅", D_MASS, 453.59237},
      // 市制质量（1 两 = 50 克，1 担 = 100 斤）与盎司
      {L"liang", L"两", D_MASS, 50.0},
      {L"dan", L"担", D_MASS, 50000.0},
      {L"ang si", L"盎司", D_MASS, 28.349523125},
      // 体积（基准：升）
      {L"hao sheng", L"毫升", D_VOL, 0.001},
      {L"sheng", L"升", D_VOL, 1.0},
      {L"li fang mi", L"立方米", D_VOL, 1000.0},
      {L"li fang li mi", L"立方厘米", D_VOL, 0.001},
      {L"jia lun", L"加仑", D_VOL, 3.785411784},
      // 面积（基准：平方米）
      {L"ping fang mi", L"平方米", D_AREA, 1.0},
      {L"gong qing", L"公顷", D_AREA, 10000.0},
      {L"mu", L"亩", D_AREA, 666.6667},
      {L"qing", L"顷", D_AREA, 66666.6666667},
      {L"ping fang li mi", L"平方厘米", D_AREA, 0.0001},
      {L"ping fang qian mi", L"平方千米", D_AREA, 1000000.0},
      // 数据（基准：字节）
      {L"zi jie", L"字节", D_DATA, 1.0},
      {L"qian zi jie", L"千字节", D_DATA, 1024.0},
      {L"zhao", L"兆", D_DATA, 1048576.0},
      {L"ji", L"吉", D_DATA, 1073741824.0},
      // 时间（基准：秒）—— D_TIME 这个维度早就声明了却一直空着，这里补上。
      // 只收"精确可换算"的：月/年长度不固定（30 天？365 天？）会误导，故不收；
      // 天/周也不收——"今天/明天/上周"这类常用词会被卷进来变成噪声候选。
      {L"hao miao", L"毫秒", D_TIME, 0.001},
      {L"miao", L"秒", D_TIME, 1.0},
      {L"fen zhong", L"分钟", D_TIME, 60.0},
      {L"xiao shi", L"小时", D_TIME, 3600.0},
  };
  n = sizeof(kU) / sizeof(kU[0]);
  return kU;
}

// 每个维度给出几个"常用对照单位"（不要和自己重复）。
inline const Unit* Companions(size_t& n) {
  static const Unit kC[] = {
      {L"", L"厘米", D_LEN, 0.01},     {L"", L"英尺", D_LEN, 0.3048},
      {L"", L"公里", D_LEN, 1000.0},   {L"", L"英寸", D_LEN, 0.0254},
      {L"", L"克", D_MASS, 1.0},       {L"", L"斤", D_MASS, 500.0},
      {L"", L"千克", D_MASS, 1000.0},  {L"", L"毫升", D_VOL, 0.001},
      {L"", L"立方米", D_VOL, 1000.0}, {L"", L"平方米", D_AREA, 1.0},
      {L"", L"亩", D_AREA, 666.6667},  {L"", L"字节", D_DATA, 1.0},
      {L"", L"千字节", D_DATA, 1024.0}, {L"", L"兆", D_DATA, 1048576.0},
      {L"", L"尺", D_LEN, 0.3333333333}, {L"", L"里", D_LEN, 500.0},
      {L"", L"两", D_MASS, 50.0},        {L"", L"立方米", D_VOL, 1000.0},
      {L"", L"秒", D_TIME, 1.0},         {L"", L"分钟", D_TIME, 60.0},
      {L"", L"小时", D_TIME, 3600.0},    {L"", L"毫秒", D_TIME, 0.001},
  };
  n = sizeof(kC) / sizeof(kC[0]);
  return kC;
}

// 数值 -> 精简字符串：整数直接输出，小数最多 6 位并去掉多余零（不用科学计数法，
// 否则 1 厘米换算成公里会显示成 "1e-05公里" 这种，很难看）。
inline std::wstring FmtNum(double v) {
  wchar_t b[64];
  if (v == (double)(long long)v && v < 1e15 && v > -1e15) {
    swprintf_s(b, L"%lld", (long long)v);
    return b;
  }
  if (v >= 1e12 || v <= -1e12) { // 极大值才用 %g，否则小数位会爆掉
    swprintf_s(b, L"%.6g", v);
    return b;
  }
  swprintf_s(b, L"%.6f", v);
  std::wstring s = b;
  while (s.size() > 1 && s.back() == L'0') s.pop_back();
  if (!s.empty() && s.back() == L'.') s.pop_back();
  return s;
}

// 由单位与数值生成候选文本：第一条是"原值"（如 1米），随后是该维度的对照单位。
inline void BuildLines(const Unit& u, double v, const wchar_t* prefix,
                       std::vector<std::wstring>& out) {
  std::wstring head = prefix ? std::wstring(prefix) : std::wstring();
  head += FmtNum(v);
  head += u.name;
  out.push_back(head);
  const double inBase = v * u.base;
  size_t cn = 0;
  const Unit* cs = Companions(cn);
  for (size_t i = 0; i < cn; ++i) {
    if (cs[i].dim != u.dim) continue;
    if (wcscmp(cs[i].name, u.name) == 0) continue;
    out.push_back(FmtNum(inBase / cs[i].base) + cs[i].name);
    if (out.size() >= 4) break; // 一条原值 + 最多三条对照
  }
}

} // namespace unitconv
