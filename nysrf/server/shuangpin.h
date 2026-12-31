// shuangpin.h — 双拼输入支持（小鹤双拼方案）
//
// 思路：双拼把每个音节压缩成 1-2 个字母（声母 + 韵母键），引擎只要在解析前把
// 双拼串"还原"成标准全拼串，后面的分词/查询/排序就完全复用，不必改任何下游逻辑。
//
// 小鹤双拼韵母键位：
//   a→a  o→o  e→e  i→i  u→u  v→ü
//   ai→d  ei→w  ao→c  ou→z  an→j  en→f  ang→h  eng→g  er→r
//   ia→x  ie→p  iao→n  iu→q  ian→m  in→b  iang→l  ing→k  iong→s
//   ua→x  uo→o  uai→k  ui→v  uan→r  un→y  uang→l  ong→s
//   üe→t  üan→r  ün→y
#pragma once
#include <string>
#include <vector>

// 双拼方案（目前只有小鹤；留出扩展位）
enum SpScheme { SP_XIAOHE = 0 };

// 把双拼串还原成标准全拼。
//   sp    : 用户输入的双拼串（只含 a-z 和分隔符 '）
//   scheme: 方案
// 返回全拼串（音节之间不加分隔符，和现有 Segment 的输入习惯一致）。
// 无法识别的片段原样保留（宁可查不到，也不要乱还原）。
std::wstring ExpandShuangpin(const std::wstring& sp, int scheme = SP_XIAOHE);
