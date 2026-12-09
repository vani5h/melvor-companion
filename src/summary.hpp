#pragma once
#include "game_activity.hpp"
#include "money_ranking.hpp"
#include <windows.h>
#include <chrono>

namespace companion {
// Non-modal. new_save is false when Melvor hasn't saved since hiding.
void show_summary(const ProgressChange& change, std::chrono::seconds hidden_for, bool new_save, HICON icon);

// dialog keys (Tab, Enter, Esc); call from the message loop
enum class RankingDivider { below_tabs, between_descriptions, below_hint, none };
enum class RankingGlow { mint, cyan, lilac, amber, rainbow };
void show_money_ranking(const MoneyRanking& ranking, HICON icon,
                        RankingDivider divider = RankingDivider::none,
                        RankingGlow glow = RankingGlow::rainbow);
HWND money_ranking_window();
bool summary_message(MSG& message);

HWND summary_window();
}
