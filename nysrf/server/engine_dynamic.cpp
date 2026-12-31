#include "server/engine.h"
#include "server/engine_internal.h"
#include "server/shuangpin.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <unordered_set>
#ifdef _WIN32
#include <atomic>
#endif
#include "server/numcn.h"
#include "server/units.h"
#include "server/lunar.h"

void Engine::AppendDynamicCands(const std::vector<uint16_t>& seq) {
  if (!sh) return;
  // 「日期/时间」类动态候选：查询时算出来、词库给不了的候选（搜狗那种能力）。
  // 统一插到**第一页的最后几个**（用户要求：首选仍是"日期/时间"这些词，动态候选放页尾）。
  // 注意四项要**反向**插到同一位置，最终顺序才是入参顺序。
  {
    std::wstring key;
    for (wchar_t c : raw)
      if (c != L'\'') key += (c >= L'A' && c <= L'Z') ? (wchar_t)(c + 32) : c;
    auto addTail = [&](std::vector<std::wstring> items) {
      if (items.empty()) return;
      size_t ins;
      if (all.size() + items.size() > (size_t)kPageSize)
        ins = ((size_t)kPageSize > items.size()) ? (size_t)kPageSize - items.size() : 0;
      else
        ins = all.size();
      for (size_t k = items.size(); k-- > 0;) all.insert(all.begin() + ins, Cand{items[k], L""});
    };
    auto shiftDay = [](int off, SYSTEMTIME& t) { // 取"今天 + off 天"的日期
      FILETIME ft{};
      if (!SystemTimeToFileTime(&t, &ft)) return;
      ULARGE_INTEGER u;
      u.LowPart = ft.dwLowDateTime;
      u.HighPart = ft.dwHighDateTime;
      u.QuadPart += (LONGLONG)off * 864000000000LL; // 一天 = 86400 秒 × 1e7
      ft.dwLowDateTime = u.LowPart;
      ft.dwHighDateTime = u.HighPart;
      FileTimeToSystemTime(&ft, &t);
    };
    SYSTEMTIME st{};
    GetLocalTime(&st);
    static const wchar_t* kWd[] = {L"日", L"一", L"二", L"三", L"四", L"五", L"六"};
    const int wd = st.wDayOfWeek % 7;
    wchar_t buf[64];
    if (key == L"riqi" || key == L"rq") {
      std::vector<std::wstring> v;
      swprintf_s(buf, L"%04d年%d月%d日", (int)st.wYear, (int)st.wMonth, (int)st.wDay);
      v.push_back(buf);
      swprintf_s(buf, L"%d月%d日", (int)st.wMonth, (int)st.wDay);
      v.push_back(buf);
      swprintf_s(buf, L"星期%s", kWd[wd]);
      v.push_back(buf);
      swprintf_s(buf, L"%04d-%02d-%02d", (int)st.wYear, (int)st.wMonth, (int)st.wDay);
      v.push_back(buf);
      addTail(v);
    } else if (key == L"shijian" || key == L"sj") {
      std::vector<std::wstring> v;
      const bool am = st.wHour < 12;
      const int h12 = (st.wHour % 12) ? (st.wHour % 12) : 12;
      swprintf_s(buf, L"%02d:%02d", (int)st.wHour, (int)st.wMinute);
      v.push_back(buf);
      swprintf_s(buf, L"%d时%d分", (int)st.wHour, (int)st.wMinute);
      v.push_back(buf);
      swprintf_s(buf, L"%s%d点%d分", am ? L"上午" : L"下午", h12, (int)st.wMinute);
      v.push_back(buf);
      swprintf_s(buf, L"%d点%d分", h12, (int)st.wMinute);
      v.push_back(buf);
      addTail(v);
    } else if (key == L"fuhao" || key == L"fh") {
      // B3: 符号大全 —— 一次列出常用符号（9 个/页，可翻页）。直接插到最前面。
      static const wchar_t* kSym[] = {
          L"。", L"，", L"、", L"；", L"：", L"？", L"！", L"…", L"——",
          L"《", L"》", L"（", L"）", L"【", L"】", L"“", L"”", L"‘", L"’",
          L"·", L"～", L"—", L"–", L"‰", L"℃", L"°", L"±", L"×", L"÷",
          L"→", L"←", L"↑", L"↓", L"↔", L"⇒", L"⇔", L"★", L"☆", L"♥",
          L"♡", L"√", L"∞", L"≈", L"≠", L"≤", L"≥", L"∫", L"∑", L"π",
          L"Ω", L"§", L"¶", L"©", L"®", L"™", L"¥", L"€", L"£", L"¢",
          L"①", L"②", L"③", L"④", L"⑤", L"⑥", L"⑦", L"⑧", L"⑨", L"⑩",
          L"Ⅰ", L"Ⅱ", L"Ⅲ", L"Ⅳ", L"Ⅴ", L"Ⅵ", L"Ⅶ", L"Ⅷ", L"Ⅸ", L"Ⅹ",
      };
      std::vector<Cand> sym;
      // 【注意】「符号」这个词本身必须排在符号大全之前 —— 否则打 fuhao 时
      // 候选全是标点符号，用户找不到"符号"这两个字（实测反馈）。
      sym.push_back({L"符号", L""});
      for (const wchar_t* c : kSym) sym.push_back({c, L""});
      sym.insert(sym.end(), all.begin(), all.end());
      all.swap(sym);
    } else if (key == L"xingqi" || key == L"xq") {
      std::vector<std::wstring> v;
      v.push_back(std::wstring(L"星期") + kWd[wd]);
      v.push_back(std::wstring(L"周") + kWd[wd]);
      addTail(v);
    } else if (key == L"zuotian" || key == L"mingtian" || key == L"jintian" ||
               key == L"qiantian" || key == L"houtian") {
      int off = 0;
      if (key == L"zuotian")
        off = -1;
      else if (key == L"mingtian")
        off = 1;
      else if (key == L"qiantian")
        off = -2;
      else if (key == L"houtian")
        off = 2;
      SYSTEMTIME t = st;
      shiftDay(off, t);
      std::vector<std::wstring> v;
      swprintf_s(buf, L"%d月%d日", (int)t.wMonth, (int)t.wDay);
      v.push_back(buf);
      swprintf_s(buf, L"%04d-%02d-%02d", (int)t.wYear, (int)t.wMonth, (int)t.wDay);
      v.push_back(buf);
      v.push_back(std::wstring(L"星期") + kWd[t.wDayOfWeek % 7]);
      addTail(v);
    }
  }

  // 「数数 / 大写金额」动态候选：整串输入的音节**全部**是数字音节时给出数值与中文写法。
  // 例：yi qian er bai san shi si -> 1234 / 一千二百三十四 / 壹仟贰佰叁拾肆。
  // 仍然是查询时算、插到第一页末尾；单个音节（si、shi 之类常用字）也走这里，
  // 但只是往页尾添一两个候选，对常用词没有影响。
  if (!seq.empty() && seq.size() <= 12) {
    long long total = 0, section = 0, cur = 0;
    bool allNum = true; // 注意别叫 all —— 会和成员变量 all（候选向量）撞名，导致 C2228
    for (uint16_t id : seq) {
      long long mul = 0, dig = 0;
      if (!CnNumSyllable(sh->dict.SyllableText(id), mul, dig)) {
        allNum = false;
        break;
      }
      if (mul >= 10 && mul <= 1000) {
        section += (cur == 0 ? 1 : cur) * mul;
        cur = 0;
      } else if (mul == 10000) {
        total += (section + cur) * 10000;
        section = 0;
        cur = 0;
      } else {
        cur = cur * 10 + dig; // 连写的数码（yi er san -> 123）
      }
    }
    if (allNum) {
      const long long val = total + section + cur;
      std::vector<std::wstring> v;
      v.push_back(CnNumToText(val, false));
      v.push_back(CnNumToText(val, true));
      wchar_t nb[32];
      swprintf_s(nb, L"%lld", val);
      v.push_back(nb);
      size_t ins;
      if (all.size() + v.size() > (size_t)kPageSize)
        ins = ((size_t)kPageSize > v.size()) ? (size_t)kPageSize - v.size() : 0;
      else
        ins = all.size();
      for (size_t k = v.size(); k-- > 0;) all.insert(all.begin() + ins, Cand{v[k], L""});
    }
  }

  // 「金额（含角分）」动态候选：数字音节 + dian(点) + 数字音节时给出人民币大写。
  // 例：yi qian er bai san shi si dian wu liu -> 壹仟贰佰叁拾肆元伍角陆分 / 1234.56
  // 小数部分按"位"读：wu liu = 五六 = 56 分 -> 5 角 6 分。
  if (seq.size() >= 3 && seq.size() <= 24) {
    size_t dip = seq.size();
    for (size_t k = 0; k < seq.size(); ++k)
      if (sh->dict.SyllableText(seq[k]) == L"dian") {
        dip = k;
        break;
      }
    if (dip != seq.size() && dip >= 1 && dip + 1 < seq.size()) {
      auto readLL = [&](size_t a, size_t b, long long& out) -> bool {
        long long total = 0, section = 0, cur = 0;
        for (size_t k = a; k < b; ++k) {
          long long mul = 0, dig = 0;
          if (!CnNumSyllable(sh->dict.SyllableText(seq[k]), mul, dig)) return false;
          if (mul >= 10 && mul <= 1000) {
            section += (cur == 0 ? 1 : cur) * mul;
            cur = 0;
          } else if (mul == 10000) {
            total += (section + cur) * 10000;
            section = 0;
            cur = 0;
          } else {
            cur = cur * 10 + dig;
          }
        }
        out = total + section + cur;
        return true;
      };
      long long ip = 0, fp = 0;
      if (readLL(0, dip, ip) && readLL(dip + 1, seq.size(), fp)) {
        long long dec = fp;
        int digits = 1;
        for (long long t = fp; t >= 10; t /= 10) ++digits;
        while (digits < 2) {
          dec *= 10;
          ++digits;
        }
        const long long jiao = (dec / 10) % 10;
        const long long fen = dec % 10;
        std::wstring s = CnNumToText(ip, true);
        s += L"元";
        if (jiao == 0 && fen == 0) {
          s += L"整";
        } else {
          if (jiao > 0) {
            s += CnNumToText(jiao, true);
            s += L"角";
          } else {
            s += L"零";
          }
          if (fen > 0) {
            s += CnNumToText(fen, true);
            s += L"分";
          }
        }
        std::vector<std::wstring> v;
        v.push_back(s);
        wchar_t b2[64];
        swprintf_s(b2, L"%lld.%02lld", ip, dec % 100);
        v.push_back(b2);
        size_t ins;
        if (all.size() + v.size() > (size_t)kPageSize)
          ins = ((size_t)kPageSize > v.size()) ? (size_t)kPageSize - v.size() : 0;
        else
          ins = all.size();
        for (size_t k = v.size(); k-- > 0;) all.insert(all.begin() + ins, Cand{v[k], L""});
      }
    }
  }

  // 「数学常量」动态候选：打关键词给出常量值（key 为整串拼音，忽略撇号与大小写）。
  {
    std::wstring key;
    for (wchar_t c : raw)
      if (c != L'\'') key += (c >= L'A' && c <= L'Z') ? (wchar_t)(c + 32) : c;
    static const struct {
      const wchar_t* k;
      const wchar_t* t;
    } kConst[] = {
        {L"yuanzhoulv", L"π ≈ 3.14159265358979"},
        {L"pai", L"π ≈ 3.14159265358979"},
        {L"genhaoer", L"√2 ≈ 1.41421356237"},
        {L"genhaosan", L"√3 ≈ 1.73205080757"},
        {L"genhaowu", L"√5 ≈ 2.23606797750"},
        {L"ziranduijishu", L"e ≈ 2.71828182846"},
        {L"huangjinbili", L"黄金比例 φ ≈ 1.61803398875"},
        {L"zhenkongguangsu", L"真空光速 c = 299792458 m/s"},
        {L"yinlijichangshu", L"引力常量 G ≈ 6.67430e-11"},
    };
    for (const auto& c : kConst) {
      if (key != c.k) continue;
      std::vector<std::wstring> v{c.t};
      size_t ins = all.size();
      if (ins + v.size() > (size_t)kPageSize)
        ins = ((size_t)kPageSize > v.size()) ? (size_t)kPageSize - v.size() : 0;
      all.insert(all.begin() + ins, Cand{v[0], L""});
      break;
    }
  }

  // 「折扣 / 百分数 / 分数 / 日期推算」——同样按 raw 匹配（绕开切分，见上面金额/算式那段的说明）。
  {
    std::wstring rk;
    for (wchar_t c : raw)
      if (c != L'\'') rk += (c >= L'A' && c <= L'Z') ? (wchar_t)(c + 32) : c;
    // 从 p 起读一段数字音节（最长匹配），p 前移
    auto readVal = [&](size_t& p, long long& v) -> bool {
      long long total = 0, section = 0, cur = 0;
      bool any = false;
      while (p < rk.size()) {
        bool hit = false;
        size_t maxL = rk.size() - p;
        if (maxL > 6) maxL = 6;
        for (size_t L = maxL; L >= 1; --L) {
          long long mul = 0, dig = 0;
          if (!CnNumSyllable(rk.substr(p, L), mul, dig)) continue;
          any = true;
          if (mul >= 10 && mul <= 1000) {
            section += (cur == 0 ? 1 : cur) * mul;
            cur = 0;
          } else if (mul == 10000) {
            total += (section + cur) * 10000;
            section = 0;
            cur = 0;
          } else {
            cur = cur * 10 + dig;
          }
          p += L;
          hit = true;
          break;
        }
        if (!hit) break;
      }
      if (!any) return false;
      v = total + section + cur;
      return true;
    };
    std::vector<std::wstring> v;
    // ① 折扣：da NUM zhe  -> 八折 = 80%
    if (rk.size() >= 5 && rk.compare(0, 2, L"da") == 0) {
      size_t q = 2;
      long long n = 0;
      if (readVal(q, n) && rk.compare(q, 3, L"zhe") == 0 && q + 3 == rk.size() && n >= 1 &&
          n <= 10) {
        wchar_t b[64];
        swprintf_s(b, L"%lld折 = %lld%%", n, n * 10);
        v.push_back(b);
      }
    }
    // ② 百分数：baifenzhi NUM -> 3%（注意 "baifenzhi" 是 9 个字符）
    if (v.empty() && rk.compare(0, 9, L"baifenzhi") == 0) {
      size_t q = 9;
      long long n = 0;
      if (readVal(q, n) && q == rk.size()) {
        wchar_t b[64];
        swprintf_s(b, L"%lld%%", n);
        v.push_back(b);
        // 中文形式只给"百分之三"这类正常写法，不给"三%"（读着别扭）
        v.push_back(std::wstring(L"百分之") + CnNumToText(n, false));
      }
    }
    // ③ 分数：NUM fenzhi NUM -> 1/3（汉语"三分之yi"分母在前）
    if (v.empty()) {
      const size_t fp = rk.find(L"fenzhi");
      if (fp != std::wstring::npos && fp > 0 && fp + 6 < rk.size()) {
        size_t q1 = 0, q2 = fp + 6;
        long long a = 0, b = 0;
        if (readVal(q1, a) && q1 == fp && readVal(q2, b) && q2 == rk.size() && a != 0) {
          wchar_t bf[64];
          swprintf_s(bf, L"%lld/%lld", b, a);
          v.push_back(bf);
        }
      }
    }
    // ⑥ 时间推算：xianzai + jia|jian + NUM + xiaoshi|fenzhong  ->  HH:MM
    //    例：xianzaijialiangerxiaoshi -> 当前时间 +2 小时
    if (v.empty() && rk.compare(0, 7, L"xianzai") == 0) {
      size_t q = 7;
      int sign = 0;
      if (rk.compare(q, 4, L"jian") == 0) {
        sign = -1;
        q += 4;
      } else if (rk.compare(q, 3, L"jia") == 0) {
        sign = 1;
        q += 3;
      }
      long long n = 0;
      if (sign != 0 && readVal(q, n)) {
        int unit = 0; // 1=小时 2=分钟
        if (rk.compare(q, 7, L"xiaoshi") == 0) {
          unit = 1;
          q += 7;
        } else if (rk.compare(q, 8, L"fenzhong") == 0) {
          unit = 2;
          q += 8;
        }
        if (unit != 0 && q == rk.size()) {
          SYSTEMTIME st{};
          GetLocalTime(&st);
          int mins = (int)st.wHour * 60 + (int)st.wMinute;
          mins += (unit == 1) ? (int)(sign * n) * 60 : (int)(sign * n);
          mins = ((mins % 1440) + 1440) % 1440;
          wchar_t b[64];
          swprintf_s(b, L"%02d:%02d", mins / 60, mins % 60);
          v.push_back(b);
        }
      }
    }
    // ⑤ 星期推算：xingqi + 星期几(1..7，中文数字) + jia|jian + NUM + tian
    //    例：xingqisanjiasantian -> 星期六。注意同样要先判 jian 再判 jia。
    if (v.empty() && rk.compare(0, 6, L"xingqi") == 0) {
      size_t q = 6;
      long long wd = 0;
      if (readVal(q, wd) && wd >= 1 && wd <= 7) {
        int sign = 0;
        if (rk.compare(q, 4, L"jian") == 0) {
          sign = -1;
          q += 4;
        } else if (rk.compare(q, 3, L"jia") == 0) {
          sign = 1;
          q += 3;
        }
        long long nd = 0;
        if (sign != 0 && readVal(q, nd) && rk.compare(q, 4, L"tian") == 0 && q + 4 == rk.size()) {
          const long long r = (((wd + sign * nd) % 7) + 7) % 7; // 0=星期日
          static const wchar_t* const kWd2[] = {L"日", L"一", L"二", L"三", L"四", L"五", L"六"};
          std::wstring s = L"星期";
          s += kWd2[r];
          v.push_back(s);
        }
      }
    }
    // ④ 日期推算：jintian|mingtian|zuotian + jia|jian + NUM + tian
    if (v.empty()) {
      int baseDays = 0;
      size_t q = 0;
      if (rk.compare(0, 7, L"jintian") == 0) {
        baseDays = 0;
        q = 7;
      } else if (rk.compare(0, 8, L"mingtian") == 0) {
        baseDays = 1;
        q = 8;
      } else if (rk.compare(0, 7, L"zuotian") == 0) {
        baseDays = -1;
        q = 7;
      }
      if (q > 0) {
        int sign = 0;
        // 注意顺序：必须先判 jian 再判 jia —— "jian..." 的前 3 个字符正是 "jia"，
        // 先判 jia 会误匹配，剩下 "n..." 就解析失败（zuotianjianwutian 曾因此不出候选）。
        if (rk.compare(q, 4, L"jian") == 0) {
          sign = -1;
          q += 4;
        } else if (rk.compare(q, 3, L"jia") == 0) {
          sign = 1;
          q += 3;
        }
        long long nd = 0;
        if (sign != 0 && readVal(q, nd) && rk.compare(q, 4, L"tian") == 0 &&
            q + 4 == rk.size()) {
          SYSTEMTIME st{};
          GetLocalTime(&st);
          FILETIME ft{};
          if (SystemTimeToFileTime(&st, &ft)) {
            ULARGE_INTEGER u{};
            u.LowPart = ft.dwLowDateTime;
            u.HighPart = ft.dwHighDateTime;
            u.QuadPart += (LONGLONG)(baseDays + sign * (int)nd) * 864000000000LL;
            ft.dwLowDateTime = u.LowPart;
            ft.dwHighDateTime = u.HighPart;
            if (FileTimeToSystemTime(&ft, &st)) {
              static const wchar_t* const kWd[] = {L"日", L"一", L"二", L"三", L"四", L"五", L"六"};
              wchar_t b[64];
              swprintf_s(b, L"%d月%d日 星期%s", (int)st.wMonth, (int)st.wDay,
                         kWd[st.wDayOfWeek % 7]);
              v.push_back(b);
            }
          }
        }
      }
    }
    if (!v.empty()) {
      size_t ins;
      if (all.size() + v.size() > (size_t)kPageSize)
        ins = ((size_t)kPageSize > v.size()) ? (size_t)kPageSize - v.size() : 0;
      else
        ins = all.size();
      for (size_t k = v.size(); k-- > 0;) all.insert(all.begin() + ins, Cand{v[k], L""});
    }
  }

  // 「金额 / 算式」——**按 raw 匹配**的版本（绕开切分）。
  // 为什么不按音节序列：切分可能把关键词拆开（dian -> di|an、jian -> ji|an、liangmi -> li|ang|mi），
  // 按音节匹配就落空 —— 单位换算当初正是靠"按 raw 紧凑拼音匹配"修好的，这里同样处理。
  // raw 去撇号转小写后，用最长匹配切成 token：数字音节 / dian / jia / jian / cheng / chu。
  {
    std::wstring rk;
    for (wchar_t c : raw)
      if (c != L'\'') rk += (c >= L'A' && c <= L'Z') ? (wchar_t)(c + 32) : c;
    if (rk.size() >= 3 && rk.size() <= 64) {
      enum { K_NUM = 1, K_DIAN, K_ADD, K_SUB, K_MUL, K_DIV };
      std::vector<int> kind;
      std::vector<long long> mulv, digv;
      size_t p = 0;
      bool ok = true;
      while (p < rk.size()) {
        if (rk.compare(p, 5, L"cheng") == 0) { kind.push_back(K_MUL); p += 5; continue; }
        if (rk.compare(p, 4, L"dian") == 0) { kind.push_back(K_DIAN); p += 4; continue; }
        if (rk.compare(p, 4, L"jian") == 0) { kind.push_back(K_SUB); p += 4; continue; }
        if (rk.compare(p, 3, L"jia") == 0) { kind.push_back(K_ADD); p += 3; continue; }
        if (rk.compare(p, 3, L"chu") == 0) { kind.push_back(K_DIV); p += 3; continue; }
        bool hit = false;
        size_t maxL = rk.size() - p;
        if (maxL > 6) maxL = 6;
        for (size_t L = maxL; L >= 1; --L) {
          long long mul = 0, dig = 0;
          if (!CnNumSyllable(rk.substr(p, L), mul, dig)) continue;
          kind.push_back(K_NUM);
          mulv.push_back(mul);
          digv.push_back(dig);
          p += L;
          hit = true;
          break;
        }
        if (!hit) { ok = false; break; }
      }
      if (ok) {
        // 把连续的 K_NUM 合成一段数值，得到形如 NUM [DIAN NUM] / NUM (OP NUM)+ 的 token 结构
        struct Seg { int kind; long long val; };
        std::vector<Seg> segs;
        size_t mi = 0; // mulv/digv 只对 K_NUM token 追加，必须用独立下标（用 kind 的下标会错位读到垃圾值）
        for (size_t k = 0; k < kind.size();) {
          if (kind[k] == K_NUM) {
            size_t j = k;
            while (j < kind.size() && kind[j] == K_NUM) ++j;
            long long total = 0, section = 0, cur = 0;
            for (size_t t = k; t < j; ++t, ++mi) {
              const long long mul = mulv[mi], dig = digv[mi];
              if (mul >= 10 && mul <= 1000) {
                section += (cur == 0 ? 1 : cur) * mul;
                cur = 0;
              } else if (mul == 10000) {
                total += (section + cur) * 10000;
                section = 0;
                cur = 0;
              } else {
                cur = cur * 10 + dig;
              }
            }
            segs.push_back({K_NUM, total + section + cur});
            k = j;
          } else {
            segs.push_back({kind[k], 0});
            ++k;
          }
        }
        std::vector<std::wstring> v;
        // ① 金额：NUM DIAN NUM
        if (segs.size() == 3 && segs[0].kind == K_NUM && segs[1].kind == K_DIAN &&
            segs[2].kind == K_NUM) {
          const long long ip = segs[0].val;
          long long dec = segs[2].val;
          int digits = 1;
          for (long long t = dec; t >= 10; t /= 10) ++digits;
          while (digits < 2) { dec *= 10; ++digits; }
          const long long jiao = (dec / 10) % 10, fen = dec % 10;
          std::wstring s = CnNumToText(ip, true);
          s += L"元";
          if (jiao == 0 && fen == 0) {
            s += L"整";
          } else {
            if (jiao > 0) { s += CnNumToText(jiao, true); s += L"角"; }
            else s += L"零";
            if (fen > 0) { s += CnNumToText(fen, true); s += L"分"; }
          }
          v.push_back(s);
          wchar_t b2[64];
          swprintf_s(b2, L"%lld.%02lld", ip, dec % 100);
          v.push_back(b2);
        }
        // ② 算式：NUM (OP NUM)+
        if (v.empty() && segs.size() >= 3 && (segs.size() % 2) == 1) {
          bool shape = true;
          for (size_t k = 0; k < segs.size(); ++k) {
            const bool wantNum = (k % 2 == 0);
            if (wantNum != (segs[k].kind == K_NUM)) { shape = false; break; }
          }
          if (shape && segs.size() <= 21) {
            std::vector<double> n2{(double)segs[0].val};
            std::vector<int> o2;
            for (size_t k = 1; k + 1 < segs.size(); k += 2) {
              const double b = (double)segs[k + 1].val;
              if (segs[k].kind == K_MUL || segs[k].kind == K_DIV) {
                const double a = n2.back();
                n2.pop_back();
                n2.push_back(segs[k].kind == K_MUL ? a * b : (b == 0.0 ? 0.0 : a / b));
              } else {
                o2.push_back(segs[k].kind);
                n2.push_back(b);
              }
            }
            double res = n2[0];
            for (size_t k = 0; k < o2.size(); ++k)
              res = (o2[k] == K_ADD) ? (res + n2[k + 1]) : (res - n2[k + 1]);
            wchar_t rb[64];
            if (res == (double)(long long)res) {
              swprintf_s(rb, L"%lld", (long long)res);
              v.push_back(rb);
              v.push_back(CnNumToText((long long)res, false));
            } else {
              swprintf_s(rb, L"%.6g", res);
              v.push_back(rb);
            }
          }
        }
        if (!v.empty()) {
          size_t ins;
          if (all.size() + v.size() > (size_t)kPageSize)
            ins = ((size_t)kPageSize > v.size()) ? (size_t)kPageSize - v.size() : 0;
          else
            ins = all.size();
          for (size_t k = v.size(); k-- > 0;) all.insert(all.begin() + ins, Cand{v[k], L""});
        }
      }
    }
  }

  // 「算式」动态候选：数字音节与运算符音节（jia 加 / jian 减 / cheng 乘 / chu 除）交替出现时求值。
  // 例：san jia wu -> 8；yi bai jian san shi -> 70；er cheng san jia si -> 10（先乘除后加减）。
  // 触发很严格：整串必须能解析成"数字 (运算符 数字)+"，否则不动 —— 避免误伤普通拼音
  //（`san jian` 这种缺右操作数的串会被判为无效）。
  if (seq.size() >= 3 && seq.size() <= 20) {
    static const struct {
      const wchar_t* k;
      int op;
    } kOps[] = {{L"jia", 1}, {L"jian", 2}, {L"cheng", 3}, {L"chu", 4}};
    auto opOf = [&](uint16_t id, int& op) {
      const std::wstring s = sh->dict.SyllableText(id);
      for (const auto& o : kOps)
        if (s == o.k) {
          op = o.op;
          return true;
        }
      return false;
    };
    // 读一段数字音节 -> 值；返回 false 表示这段为空或含非法音节
    auto readNum = [&](size_t& i, double& val) -> bool {
      long long total = 0, section = 0, cur = 0;
      bool any = false;
      while (i < seq.size()) {
        int op = 0;
        if (opOf(seq[i], op)) break;
        long long mul = 0, dig = 0;
        if (!CnNumSyllable(sh->dict.SyllableText(seq[i]), mul, dig)) break;
        any = true;
        if (mul >= 10 && mul <= 1000) {
          section += (cur == 0 ? 1 : cur) * mul;
          cur = 0;
        } else if (mul == 10000) {
          total += (section + cur) * 10000;
          section = 0;
          cur = 0;
        } else {
          cur = cur * 10 + dig;
        }
        ++i;
      }
      if (!any) return false;
      val = (double)(total + section + cur);
      return true;
    };
    std::vector<double> nums;
    std::vector<int> ops;
    size_t i = 0;
    bool ok = true;
    double first = 0;
    if (!readNum(i, first))
      ok = false;
    else
      nums.push_back(first);
    while (ok && i < seq.size()) {
      int op = 0;
      if (!opOf(seq[i], op)) {
        ok = false;
        break;
      }
      ++i;
      ops.push_back(op);
      double nx = 0;
      if (!readNum(i, nx)) {
        ok = false;
        break;
      }
      nums.push_back(nx);
    }
    if (ok && !ops.empty() && nums.size() == ops.size() + 1 && i == seq.size()) {
      // 先乘除
      std::vector<double> n2{nums[0]};
      std::vector<int> o2;
      for (size_t k = 0; k < ops.size(); ++k) {
        if (ops[k] == 3 || ops[k] == 4) {
          const double a = n2.back();
          n2.pop_back();
          const double b = nums[k + 1];
          n2.push_back(ops[k] == 3 ? a * b : (b == 0.0 ? 0.0 : a / b));
        } else {
          o2.push_back(ops[k]);
          n2.push_back(nums[k + 1]);
        }
      }
      // 再加减
      double res = n2[0];
      for (size_t k = 0; k < o2.size(); ++k)
        res = (o2[k] == 1) ? (res + n2[k + 1]) : (res - n2[k + 1]);
      std::vector<std::wstring> v;
      wchar_t rb[64];
      if (res == (double)(long long)res) {
        swprintf_s(rb, L"%lld", (long long)res);
        v.push_back(rb);
        v.push_back(CnNumToText((long long)res, false));
      } else {
        swprintf_s(rb, L"%.6g", res);
        v.push_back(rb);
      }
      size_t ins;
      if (all.size() + v.size() > (size_t)kPageSize)
        ins = ((size_t)kPageSize > v.size()) ? (size_t)kPageSize - v.size() : 0;
      else
        ins = all.size();
      for (size_t k = v.size(); k-- > 0;) all.insert(all.begin() + ins, Cand{v[k], L""});
    }
  }

  // 「单位换算」动态候选：输入末尾是单位名的音节、前面（可选）是数字音节时给出换算。
  // 例：yimi -> 1米 / 100厘米 / 3.28084英尺；wubaike -> 500克 / 0.5千克 / 1斤。
  // 用拼音触发是因为组合串里只有字母（数字键直接放行，不进 raw）。
  if (!seq.empty()) {
    size_t un = 0;
    const unitconv::Unit* us = unitconv::Units(un);
    bool anyHit = false; // 块级标志：主循环与下面的兜底共用
    // 单音节裸单位名（ma=码、mi=米、jin=斤…）会和普通汉字拼音撞车：
    // 打 ma 只想出马/吗/麻/码/妈，不该蹦出「1码=91.44厘米」。
    // 所以单音节单位必须带数字前缀（yima…）才触发；多音节单位名（limi/yingchi）
    // 裸输入仍可换算（原来 start=0 的路径）。
    for (size_t start = (seq.size() == 1 ? 1 : 0); start < seq.size() && !anyHit; ++start) {
      std::wstring tail;
      for (size_t i = start; i < seq.size(); ++i) {
        if (i > start) tail += L" ";
        tail += sh->dict.SyllableText(seq[i]);
      }
      bool hit = false;
      for (size_t k = 0; k < un && !hit; ++k) {
        if (tail != us[k].syl) continue;
        // 前缀（数字）解析；为空则视为 1
        double v = 1.0;
        bool ok = true;
        if (start > 0) {
          long long total = 0, section = 0, cur = 0;
          for (size_t i = 0; i < start; ++i) {
            long long mul = 0, dig = 0;
            if (!CnNumSyllable(sh->dict.SyllableText(seq[i]), mul, dig)) {
              ok = false;
              break;
            }
            if (mul >= 10 && mul <= 1000) {
              section += (cur == 0 ? 1 : cur) * mul;
              cur = 0;
            } else if (mul == 10000) {
              total += (section + cur) * 10000;
              section = 0;
              cur = 0;
            } else {
              cur = cur * 10 + dig;
            }
          }
          if (ok) v = (double)(total + section + cur);
        }
        if (!ok) continue;
        std::vector<std::wstring> v2;
        unitconv::BuildLines(us[k], v, nullptr, v2);
        size_t ins = all.size();
        if (ins + v2.size() > (size_t)kPageSize)
          ins = ((size_t)kPageSize > v2.size()) ? (size_t)kPageSize - v2.size() : 0;
        for (size_t q = v2.size(); q-- > 0;) all.insert(all.begin() + ins, Cand{v2[q], L""});
        hit = true;
      }
      if (hit) {
        anyHit = true;
        break;
      }
    }
    // 兜底：直接拿 raw（去撇号、转小写）匹配单位名的**紧凑拼音**。
    // 因为切分可能把 liangmi 切成 li|ang|mi（"[li,an]" 离岸也是个词且词频更高），
    // 于是上面按音节序列匹配单位就落空了；这里按原串尾部匹配，再把前缀切成数字音节。
    if (!anyHit) {
      std::wstring r;
      for (wchar_t c : raw)
        if (c != L'\'') r += (c >= L'A' && c <= L'Z') ? (wchar_t)(c + 32) : c;
      for (size_t k = 0; k < un && !anyHit; ++k) {
        std::wstring u;
        for (const wchar_t* q = us[k].syl; *q; ++q)
          if (*q != L' ') u += *q;
        if (u.empty() || r.size() <= u.size()) continue;
        if (r.compare(r.size() - u.size(), u.size(), u) != 0) continue;
        const std::wstring pre = r.substr(0, r.size() - u.size());
        long long total = 0, section = 0, cur = 0;
        bool ok = true;
        for (size_t p = 0; p < pre.size();) {
          bool got = false;
          const size_t maxL = (pre.size() - p > 6) ? 6 : (pre.size() - p);
          for (size_t L = maxL; L >= 1; --L) {
            long long mul = 0, dig = 0;
            if (!CnNumSyllable(pre.substr(p, L), mul, dig)) continue;
            if (mul >= 10 && mul <= 1000) {
              section += (cur == 0 ? 1 : cur) * mul;
              cur = 0;
            } else if (mul == 10000) {
              total += (section + cur) * 10000;
              section = 0;
              cur = 0;
            } else {
              cur = cur * 10 + dig;
            }
            p += L;
            got = true;
            break;
          }
          if (!got) {
            ok = false;
            break;
          }
        }
        if (!ok) continue;
        const double v = (double)(total + section + cur);
        std::vector<std::wstring> v3;
        unitconv::BuildLines(us[k], v, nullptr, v3);
        size_t ins = all.size();
        if (ins + v3.size() > (size_t)kPageSize)
          ins = ((size_t)kPageSize > v3.size()) ? (size_t)kPageSize - v3.size() : 0;
        for (size_t q = v3.size(); q-- > 0;) all.insert(all.begin() + ins, Cand{v3[q], L""});
        anyHit = true;
      }
    }
  }

  // 「生肖 / 十二时辰」静态表动态候选（按 raw 匹配，绕开切分）。
  //   shengxiao            -> 十二生肖全表
  //   shengxiao jiujiuling -> 1990 年出生的属相（年份用拼音数字，逐位读）
  //   shichen              -> 十二时辰与对应时段
  {
    std::wstring rk;
    for (wchar_t c : raw)
      if (c != L'\'') rk += (c >= L'A' && c <= L'Z') ? (wchar_t)(c + 32) : c;
    static const wchar_t* const kSheng[] = {L"鼠", L"牛", L"虎", L"兔", L"龙", L"蛇",
                                            L"马", L"羊", L"猴", L"鸡", L"狗", L"猪"};
    static const wchar_t* const kShi[][3] = {
        {L"zi", L"子时", L"23:00-01:00"},   {L"chou", L"丑时", L"01:00-03:00"},
        {L"yin", L"寅时", L"03:00-05:00"},  {L"mao", L"卯时", L"05:00-07:00"},
        {L"chen", L"辰时", L"07:00-09:00"}, {L"si", L"巳时", L"09:00-11:00"},
        {L"wu", L"午时", L"11:00-13:00"},   {L"wei", L"未时", L"13:00-15:00"},
        {L"shen", L"申时", L"15:00-17:00"}, {L"you", L"酉时", L"17:00-19:00"},
        {L"xu", L"戌时", L"19:00-21:00"},   {L"hai", L"亥时", L"21:00-23:00"}};
    std::vector<std::wstring> v;
    if (rk.compare(0, 9, L"shengxiao") == 0) {
      const std::wstring tail = rk.substr(9);
      if (tail.empty()) {
        std::wstring s;
        for (size_t i = 0; i < 12; ++i) s += kSheng[i];
        v.push_back(s);
      } else {
        // 年份：逐位读拼音数字（jiu jiu ling -> 990，需补足 4 位）
        long long yr = 0;
        size_t p = 0;
        bool ok = true;
        while (p < tail.size()) {
          bool got = false;
          const size_t maxL = (tail.size() - p > 6) ? 6 : (tail.size() - p);
          for (size_t L = maxL; L >= 1; --L) {
            long long mul = 0, dig = 0;
            if (!CnNumSyllable(tail.substr(p, L), mul, dig)) continue;
            if (mul != 0) continue; // 年份是逐位读，不接受十百千
            yr = yr * 10 + dig;
            p += L;
            got = true;
            break;
          }
          if (!got) {
            ok = false;
            break;
          }
        }
        if (ok && yr > 0) {
          wchar_t yb[64];
          swprintf_s(yb, L"%lld 年 属 ", yr);
          std::wstring s = yb;
          s += kSheng[((yr - 4) % 12 + 12) % 12];
          v.push_back(s);
        }
      }
    } else if (rk.compare(0, 7, L"shichen") == 0 && rk.size() == 7) {
      for (size_t i = 0; i < 12; ++i) {
        std::wstring s = kShi[i][1];
        s += L" ";
        s += kShi[i][2];
        v.push_back(s);
        if (v.size() >= 4) break;
      }
    }
    if (!v.empty()) {
      size_t ins;
      if (all.size() + v.size() > (size_t)kPageSize)
        ins = ((size_t)kPageSize > v.size()) ? (size_t)kPageSize - v.size() : 0;
      else
        ins = all.size();
      for (size_t k = v.size(); k-- > 0;) all.insert(all.begin() + ins, Cand{v[k], L""});
    }
  }

  // 「进制转换」动态候选（按 raw 匹配）。
  // 数字键 0-9 不进 raw，所以数字一律用**拼音数字**（ling/yi/er/…，支持十/百/千/万写法）；
  // 十六进制的 a-f 本身是字母，可直接打进 raw。
  //   erjinzhiyilingyiling -> 0b1010 / 十进制 10 / 0xA / 0o12 / 十
  //   shiliujinzhiershiba  -> 0x28 / 十进制 40 / 0b101000 / 0o50 / 四十
  //   shiliujinzhiff       -> 0xFF / 十进制 255 / …
  // 输出顺序：**源进制形式在最前**，然后十进制、十六进制、二进制、八进制、中文数字。
  {
    std::wstring rk;
    for (wchar_t c : raw)
      if (c != L'\'') rk += (c >= L'A' && c <= L'Z') ? (wchar_t)(c + 32) : c;
    static const struct { const wchar_t* key; int base; } kRadix[] = {
        {L"erjinzhi", 2}, {L"bajinzhi", 8}, {L"shiliujinzhi", 16},
        {L"shiliuzhi", 16}, {L"shijinzhi", 10}};
    for (const auto& rd : kRadix) {
      const size_t kl = wcslen(rd.key);
      if (rk.size() <= kl || rk.compare(0, kl, rd.key) != 0) continue;
      const std::wstring tail = rk.substr(kl);
      long long val = 0;
      bool bad = false, any = false;
      // ① 纯 a-f 字母：按该进制的数字逐位读
      bool lettersOnly = !tail.empty();
      for (wchar_t c : tail)
        if (!(c >= L'a' && c <= L'f')) { lettersOnly = false; break; }
      if (lettersOnly) {
        for (wchar_t c : tail) {
          const int d = c - L'a' + 10;
          if (d >= rd.base) { bad = true; break; }
          val = val * rd.base + d;
          any = true;
        }
      } else {
        // ② 中文数字：整串读成数值（支持 十/百/千/万），再把其十进制数字串当作该进制的各位
        long long n = 0, section = 0, cur = 0;
        bool ok = !tail.empty();
        size_t p = 0;
        while (ok && p < tail.size()) {
          bool got = false;
          const size_t maxL = (tail.size() - p > 4) ? 4 : (tail.size() - p);
          for (size_t L = maxL; L >= 1; --L) {
            long long mul = 0, dig = 0;
            if (!CnNumSyllable(tail.substr(p, L), mul, dig)) continue;
            if (mul >= 10 && mul <= 1000) {
              section += (cur == 0 ? 1 : cur) * mul;
              cur = 0;
            } else if (mul == 10000) {
              n += (section + cur) * 10000;
              section = 0;
              cur = 0;
            } else {
              cur = cur * 10 + dig;
            }
            p += L;
            got = true;
            break;
          }
          if (!got) { ok = false; break; }
        }
        n += section + cur;
        if (!ok || n <= 0) {
          bad = true;
        } else {
          wchar_t db[32];
          swprintf_s(db, L"%lld", n);
          for (const wchar_t* q = db; *q; ++q) {
            const int d = (int)(*q - L'0');
            if (d >= rd.base) { bad = true; break; }
            val = val * rd.base + d;
            any = true;
          }
        }
      }
      if (!bad && any && val <= 0xFFFFFFFFLL) {
        std::vector<std::wstring> rv;
        wchar_t b[96];
        auto repr = [&](int base) {
          std::wstring dg;
          long long t = val;
          if (t == 0) dg = L"0";
          while (t > 0) {
            const int d = (int)(t % base);
            dg.insert(dg.begin(), (wchar_t)(d < 10 ? (L'0' + d) : (L'a' + d - 10)));
            t /= base;
          }
          const wchar_t* pre = (base == 16) ? L"0x" : (base == 8) ? L"0o" : (base == 2) ? L"0b" : L"";
          return std::wstring(pre) + dg;
        };
        // 只保留最多 4 条，保证"源进制 / 十进制 / 十六进制 / 二进制"这四条稳定露出
        // （页面只有 9 格，之前 5-6 条会把"十进制"挤出去）。八进制与中文数字仅在有余额时补。
        rv.push_back(repr(rd.base));      // 源进制在最前
        if (rd.base != 10) { swprintf_s(b, L"十进制 %lld", val); rv.push_back(b); }
        if (rv.size() < 4 && rd.base != 16) rv.push_back(repr(16));
        if (rv.size() < 4 && rd.base != 2) rv.push_back(repr(2));
        if (rv.size() < 4 && rd.base != 8) rv.push_back(repr(8));
        if (rv.size() < 4) rv.push_back(CnNumToText(val, false));
        if (rv.size() > 4) rv.resize(4);
        size_t ins;
        if (all.size() + rv.size() > (size_t)kPageSize)
          ins = ((size_t)kPageSize > rv.size()) ? (size_t)kPageSize - rv.size() : 0;
        else
          ins = all.size();
        for (size_t q = rv.size(); q-- > 0;) all.insert(all.begin() + ins, Cand{rv[q], L""});
      }
      break;
    }
  }

  // 「元素周期表 / 星座 / 罗马数字」静态表动态候选（全部按 raw 匹配，绕开切分）。
  //   yuansu tie / yuansutie  -> 铁 Fe 26
  //   xingzuo                 -> 12 星座表；xingzuoshizi -> 狮子座 7.23-8.22
  //   luomashuzi / luoma 1994 -> MCMXCIV
  {
    std::wstring rk;
    for (wchar_t c : raw)
      if (c != L'\'') rk += (c >= L'A' && c <= L'Z') ? (wchar_t)(c + 32) : c;
    // ① 元素：只收 1-36 号（都是常用字；37 号以后多为生僻字/扩展区，需要时再补）
    static const struct {
      const wchar_t* py;
      const wchar_t* cn;
      const wchar_t* sym;
      int z;
    } kEl[] = {
        {L"qing", L"氢", L"H", 1},    {L"hai", L"氦", L"He", 2},   {L"li", L"锂", L"Li", 3},
        {L"pi", L"铍", L"Be", 4},     {L"peng", L"硼", L"B", 5},   {L"tan", L"碳", L"C", 6},
        {L"dan", L"氮", L"N", 7},     {L"yang", L"氧", L"O", 8},   {L"fu", L"氟", L"F", 9},
        {L"nai", L"氖", L"Ne", 10},   {L"na", L"钠", L"Na", 11},   {L"mei", L"镁", L"Mg", 12},
        {L"lv", L"铝", L"Al", 13},    {L"gui", L"硅", L"Si", 14},  {L"lin", L"磷", L"P", 15},
        {L"liu", L"硫", L"S", 16},    {L"lv", L"氯", L"Cl", 17},   {L"ya", L"氩", L"Ar", 18},
        {L"jia", L"钾", L"K", 19},    {L"gai", L"钙", L"Ca", 20},  {L"kang", L"钪", L"Sc", 21},
        {L"tai", L"钛", L"Ti", 22},   {L"fan", L"钒", L"V", 23},   {L"ge", L"铬", L"Cr", 24},
        {L"meng", L"锰", L"Mn", 25},  {L"tie", L"铁", L"Fe", 26},  {L"gu", L"钴", L"Co", 27},
        {L"nie", L"镍", L"Ni", 28},   {L"tong", L"铜", L"Cu", 29}, {L"xin", L"锌", L"Zn", 30},
        {L"jia", L"镓", L"Ga", 31},   {L"zhe", L"锗", L"Ge", 32},  {L"shen", L"砷", L"As", 33},
        {L"xi", L"硒", L"Se", 34},    {L"xiu", L"溴", L"Br", 35},  {L"ke", L"氪", L"Kr", 36},
        // 37-103 号（104 号以后中文名多为扩展区字形，很多字体缺字，暂不收）
        {L"ru", L"铷", L"Rb", 37}, {L"si", L"锶", L"Sr", 38}, {L"yi", L"钇", L"Y", 39}, {L"gao", L"锆", L"Zr", 40},
        {L"ni", L"铌", L"Nb", 41}, {L"mu", L"钼", L"Mo", 42}, {L"de", L"锝", L"Tc", 43}, {L"liao", L"钌", L"Ru", 44},
        {L"lao", L"铑", L"Rh", 45}, {L"ba", L"钯", L"Pd", 46}, {L"yin", L"银", L"Ag", 47}, {L"ge", L"镉", L"Cd", 48},
        {L"yin", L"铟", L"In", 49}, {L"xi", L"锡", L"Sn", 50}, {L"ti", L"锑", L"Sb", 51}, {L"di", L"碲", L"Te", 52},
        {L"dian", L"碘", L"I", 53}, {L"xian", L"氙", L"Xe", 54}, {L"se", L"铯", L"Cs", 55}, {L"bei", L"钡", L"Ba", 56},
        {L"lan", L"镧", L"La", 57}, {L"shi", L"铈", L"Ce", 58}, {L"pu", L"镨", L"Pr", 59}, {L"nv", L"钕", L"Nd", 60},
        {L"po", L"钷", L"Pm", 61}, {L"shan", L"钐", L"Sm", 62}, {L"you", L"铕", L"Eu", 63}, {L"ga", L"钆", L"Gd", 64},
        {L"te", L"铽", L"Tb", 65}, {L"di", L"镝", L"Dy", 66}, {L"huo", L"钬", L"Ho", 67}, {L"er", L"铒", L"Er", 68},
        {L"diu", L"铥", L"Tm", 69}, {L"yi", L"镱", L"Yb", 70}, {L"lu", L"镥", L"Lu", 71}, {L"ha", L"铪", L"Hf", 72},
        {L"tan", L"钽", L"Ta", 73}, {L"wu", L"钨", L"W", 74}, {L"lai", L"铼", L"Re", 75}, {L"e", L"锇", L"Os", 76},
        {L"yi", L"铱", L"Ir", 77}, {L"bo", L"铂", L"Pt", 78}, {L"jin", L"金", L"Au", 79}, {L"gong", L"汞", L"Hg", 80},
        {L"ta", L"铊", L"Tl", 81}, {L"qian", L"铅", L"Pb", 82}, {L"bi", L"铋", L"Bi", 83}, {L"po", L"钋", L"Po", 84},
        {L"ai", L"砹", L"At", 85}, {L"dong", L"氡", L"Rn", 86}, {L"fang", L"钫", L"Fr", 87}, {L"lei", L"镭", L"Ra", 88},
        {L"a", L"锕", L"Ac", 89}, {L"tu", L"钍", L"Th", 90}, {L"pu", L"镤", L"Pa", 91}, {L"you", L"铀", L"U", 92},
        {L"na", L"镎", L"Np", 93}, {L"bu", L"钚", L"Pu", 94}, {L"mei", L"镅", L"Am", 95}, {L"ju", L"锔", L"Cm", 96},
        {L"pei", L"锫", L"Bk", 97}, {L"kai", L"锎", L"Cf", 98}, {L"ai", L"锿", L"Es", 99}, {L"fei", L"镄", L"Fm", 100},
        {L"men", L"钔", L"Md", 101}, {L"nuo", L"锘", L"No", 102}, {L"lao", L"铹", L"Lr", 103},
        // 104-118 号：中文名在扩展区（BMP 之外，UTF-16 代理对）。若候选窗字体
        // 缺字会显示成方块，需要时整段删掉即可。
        {L"lu", L"𬬻", L"Rf", 104}, {L"du", L"𬭊", L"Db", 105}, {L"xi", L"𬭳", L"Sg", 106}, {L"bo", L"𬭛", L"Bh", 107},
        {L"hei", L"𬭶", L"Hs", 108}, {L"mai", L"鿏", L"Mt", 109}, {L"da", L"𫟼", L"Ds", 110}, {L"lun", L"𬬭", L"Rg", 111},
        {L"ge", L"鎶", L"Cn", 112}, {L"ni", L"鉨", L"Nh", 113}, {L"fu", L"鈇", L"Fl", 114}, {L"mo", L"镆", L"Mc", 115},
        {L"li", L"鉝", L"Lv", 116}, {L"tian", L"鿬", L"Ts", 117}, {L"ao", L"鿫", L"Og", 118},
    };
    static const wchar_t* const kXz[][3] = {
        {L"baiyang", L"白羊座", L"3.21-4.19"},   {L"jinniu", L"金牛座", L"4.20-5.20"},
        {L"shuangzi", L"双子座", L"5.21-6.21"},  {L"juxie", L"巨蟹座", L"6.22-7.22"},
        {L"shizi", L"狮子座", L"7.23-8.22"},     {L"chunv", L"处女座", L"8.23-9.22"},
        {L"tiancheng", L"天秤座", L"9.23-10.23"}, {L"tianxie", L"天蝎座", L"10.24-11.22"},
        {L"sheshou", L"射手座", L"11.23-12.21"}, {L"mojie", L"摩羯座", L"12.22-1.19"},
        {L"shuiping", L"水瓶座", L"1.20-2.18"},  {L"shuangyu", L"双鱼座", L"2.19-3.20"},
    };
    std::vector<std::wstring> v;
    if (rk.compare(0, 6, L"yuansu") == 0) {
      const std::wstring t = rk.substr(6);
      if (t.empty()) {
        // 【体检修正】118 个元素按每行 12 个会产出 10 条，远超候选页的 9 格，
        // 插位会退化成 ins=0 把整页顶掉。这里限制最多 4 行（=48 个元素）。
        const size_t kElN = sizeof(kEl) / sizeof(kEl[0]);
        std::wstring s;
        for (size_t i = 0; i < kElN && v.size() < 4; ++i) {
          s += kEl[i].cn;
          if (i % 12 == 11 || i + 1 == kElN) {
            v.push_back(s);
            s.clear();
          }
        }
      } else {
        for (const auto& e : kEl) {
          if (t == e.py) {
            wchar_t b[64];
            swprintf_s(b, L"%s %s %d", e.cn, e.sym, e.z);
            v.push_back(b);
            break;
          }
        }
      }
    } else if (rk.compare(0, 7, L"xingzuo") == 0) {
      const std::wstring t = rk.substr(7);
      if (t.empty()) {
        for (size_t i = 0; i < 12; ++i) {
          std::wstring s = kXz[i][1];
          s += L" ";
          s += kXz[i][2];
          v.push_back(s);
          if (v.size() >= 4) break;
        }
      } else {
        for (const auto& x : kXz) {
          if (t == x[0]) {
            std::wstring s = x[1];
            s += L" ";
            s += x[2];
            v.push_back(s);
            break;
          }
        }
      }
    } else if (rk.compare(0, 5, L"luoma") == 0) {
      // 【两个 bug 同一个根因】compare(0, N, 字面量) 里的 N 必须**等于字面量长度**。
      // luoma 是 5 个字符，早先写成了 6：于是只有 rk 正好 5 个字符（裸 "luoma"）时
      // 子串被截成 5 才碰巧相等，进入分支后 substr(6) 越界崩溃；
      // 而 rk 更长时（luomaershi 等）子串是 6 个字符 "luomae"，永不相等 → 分支不执行。
      // 所以既崩又不出候选。下面 preLen 也随之改为 5。
      const size_t preLen = (rk.size() >= 10 && rk.compare(0, 10, L"luomashuzi") == 0) ? 10 : 5;
      const std::wstring t = (rk.size() > preLen) ? rk.substr(preLen) : std::wstring();
      long long n = 0;
      bool bad = false;
      size_t p = 0;
      while (p < t.size() && n <= 100000) {
        bool got = false;
        // 数词音节最长 4 个字符（ling/qian）。限长很关键：CnNumSyllable 会把多个音节
        // （如 "ershi"）整串吃下却只回 dig=0，于是 n 被算成 0、又被 n>=1 拒掉
        // —— 这正是 luomaershi 查不出 XX 的原因（候选根本没进 all）。
        const size_t maxL = (t.size() - p > 4) ? 4 : (t.size() - p);
        for (size_t L = maxL; L >= 1; --L) {
          long long mul = 0, dig = 0;
          if (!CnNumSyllable(t.substr(p, L), mul, dig)) continue;
          if (mul == 0) {
            n = n * 10 + dig; // 数字位（年份逐位读也走这里）
          } else if (mul == 10000) {
            n = (n == 0 ? 1 : n) * 10000;
          } else {
            n = (n == 0 ? 1 : n) * mul; // 十/百/千
          }
          p += L;
          got = true;
          break;
        }
        if (!got) {
          bad = true;
          break;
        }
      }
      if (!bad && n >= 1 && n <= 3999) {
        struct RV { int v; const wchar_t* r; };
        const RV kR2[] = {{1000, L"M"}, {900, L"CM"}, {500, L"D"}, {400, L"CD"},
                          {100, L"C"},  {90, L"XC"},  {50, L"L"},  {40, L"XL"},
                          {10, L"X"},   {9, L"IX"},   {5, L"V"},   {4, L"IV"},
                          {1, L"I"}};
        std::wstring s;
        long long m = n;
        for (const RV& e : kR2)
          while (m >= e.v) {
            s += e.r;
            m -= e.v;
          }
        if (!s.empty()) v.push_back(s);
      }
    }
    if (!v.empty()) {
      size_t ins;
      if (all.size() + v.size() > (size_t)kPageSize)
        ins = ((size_t)kPageSize > v.size()) ? (size_t)kPageSize - v.size() : 0;
      else
        ins = all.size();
      for (size_t k = v.size(); k-- > 0;) all.insert(all.begin() + ins, Cand{v[k], L""});
    }
  }

  // 「农历 / 节气」动态候选：打 nongli/nl 出今天的农历，打 jieqi/jq 出最近的下一个节气。
  // 数据与算法见 server/lunar.h + lunar_data.h（取自 npm 包 solarlunar，已用已知春节自检）。
  {
    std::wstring key;
    for (wchar_t c : raw)
      if (c != L'\'') key += (c >= L'A' && c <= L'Z') ? (wchar_t)(c + 32) : c;
    if (key == L"nongli" || key == L"nl" || key == L"jieqi" || key == L"jq") {
      SYSTEMTIME st{};
      GetLocalTime(&st);
      std::vector<std::wstring> v;
      wchar_t b[96];
      if (key == L"nongli" || key == L"nl") {
        const lunarcal::LunarDate ld = lunarcal::SolarToLunar((int)st.wYear, (int)st.wMonth, (int)st.wDay);
        if (ld.ok()) {
          v.push_back(std::wstring(L"农历") + lunarcal::LunarText(ld));
          swprintf_s(b, L"%d年%s", ld.year, lunarcal::LunarText(ld).c_str());
          v.push_back(b);
          v.push_back(lunarcal::GanZhiYear(ld.year) + L"年" + lunarcal::AnimalOf(ld.year));
        }
      } else {
        int ny = 0, nm = 0;
        const int n = lunarcal::NextTerm((int)st.wYear, (int)st.wMonth, (int)st.wDay, ny, nm);
        if (n) {
          const int dd = lunarcal::TermDay(ny, n);
          swprintf_s(b, L"%s %d月%d日", lunarcal::TermName(n), nm, dd);
          v.push_back(b);
          v.push_back(lunarcal::TermName(n));
        }
      }
      if (!v.empty()) {
        size_t ins = all.size();
        if (ins + v.size() > (size_t)kPageSize)
          ins = ((size_t)kPageSize > v.size()) ? (size_t)kPageSize - v.size() : 0;
        for (size_t q = v.size(); q-- > 0;) all.insert(all.begin() + ins, Cand{v[q], L""});
      }
    }
  }
}
