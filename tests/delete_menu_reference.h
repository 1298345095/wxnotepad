// Captured from Notepad4 89b8b36 by reference_capture/capture_delete_menu.py.
#pragma once
#include <array>
namespace DeleteReference {
struct Range {
    long anchor;
    long caret;
    long anchorVirtual;
    long caretVirtual;
};
struct State {
    const char* text;
    int mode;
    int main;
    int selections;
    bool modified;
    bool undo;
    bool redo;
    const char* visible;
    std::array<Range, 2> ranges;
};
struct Fixture {
    const char* name;
    const char* text;
    long anchor;
    long caret;
    int setup;
    bool readonly;
    int command;
    bool enabled;
    State before;
    State after;
    State undone;
    State redone;
};
// Share identical captured states without deriving any expected field.
inline constexpr State state0 = {"", 0, 0, 1, false, false, false, "1", {{{0, 0, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state1 = {"one two", 0, 0, 1, false, false, false, "1", {{{5, 5, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state2 = {"wo", 0, 0, 1, true, true, false, "1", {{{0, 0, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state3 = {"one two", 0, 0, 1, false, false, true, "1", {{{5, 5, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state4 = {"one t", 0, 0, 1, true, true, false, "1", {{{5, 5, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state5 = {"one wo", 0, 0, 1, true, true, false, "1", {{{4, 4, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state6 = {
    " \t word\r\nnext", 0, 0, 1, false, false, false, "11", {{{3, 3, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state7 = {"word\r\nnext", 0, 0, 1, true, true, false, "11", {{{0, 0, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state8 = {" \t word\r\nnext", 0, 0, 1, false, false, true, "11", {{{3, 3, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state9 = {" \t \r\nnext", 0, 0, 1, true, true, false, "11", {{{3, 3, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state10 = {"first\r\nnext", 0, 0, 1, false, false, false, "11", {{{7, 7, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state11 = {"first\r\n", 0, 0, 1, true, true, false, "11", {{{7, 7, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state12 = {"first\r\nnext", 0, 0, 1, false, false, true, "11", {{{7, 7, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state13 = {"firstnext", 0, 0, 1, true, true, false, "1", {{{5, 5, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state14 = {"first\r\nnext", 0, 0, 1, false, false, false, "11", {{{5, 5, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state15 = {"\r\nnext", 0, 0, 1, true, true, false, "11", {{{0, 0, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state16 = {"first\r\nnext", 0, 0, 1, false, false, true, "11", {{{5, 5, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state17 = {"first\r\n\r\nlast",           0, 0, 1, false, false, false, "111",
                                  {{{7, 7, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state18 = {"first\r\nlast", 0, 0, 1, true, true, false, "11", {{{5, 5, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state19 = {"first\r\n\r\nlast",           0, 0, 1, false, false, true, "111",
                                  {{{7, 7, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state20 = {"first\r\nlast", 0, 0, 1, true, true, false, "11", {{{7, 7, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state21 = {"中文😀 one\r\nnext\rlast\n",    0, 0, 1, false, false, false, "1111",
                                  {{{11, 11, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state22 = {"one\r\nnext\rlast\n",         0, 0, 1, true, true, false, "1111",
                                  {{{0, 0, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state23 = {"中文😀 one\r\nnext\rlast\n",    0, 0, 1, false, false, true, "1111",
                                  {{{11, 11, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state24 = {"中文😀 \r\nnext\rlast\n",       0, 0, 1, true, true, false, "1111",
                                  {{{11, 11, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state25 = {"中文one\r\nnext\rlast\n",     0, 0, 1, true, true, false, "1111",
                                  {{{6, 6, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state26 = {
    "one two\r\nlast", 0, 0, 1, false, false, false, "11", {{{7, 1, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state27 = {"ne two\r\nlast", 0, 0, 1, true, true, false, "11", {{{6, 0, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state28 = {"one two\r\nlast", 0, 0, 1, false, false, true, "11", {{{7, 1, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state29 = {"o\r\nlast", 0, 0, 1, true, true, false, "11", {{{1, 1, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state30 = {"one two\r\nlast", 0, 0, 1, false, false, true, "11", {{{1, 1, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state31 = {
    "one two\r\nlast", 0, 0, 1, false, false, false, "11", {{{1, 1, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state32 = {
    "one two\r\nabc def", 1, 1, 2, false, false, false, "11", {{{1, 2, 0, 0}, {10, 11, 0, 0}}}};
inline constexpr State state33 = {"e two\r\nc def", 1, 1, 2, true, true, false, "11", {{{0, 0, 0, 0}, {7, 7, 0, 0}}}};
inline constexpr State state34 = {
    "one two\r\nabc def", 1, 1, 2, false, false, true, "11", {{{1, 2, 0, 0}, {10, 11, 0, 0}}}};
inline constexpr State state35 = {"on\r\nab", 1, 1, 2, true, true, false, "11", {{{2, 2, 0, 0}, {6, 6, 0, 0}}}};
inline constexpr State state36 = {"on\r\nab", 1, 1, 2, true, true, false, "11", {{{1, 2, 0, 0}, {5, 6, 0, 0}}}};
inline constexpr State state37 = {
    "one two\r\nabc def", 0, 0, 1, false, false, false, "11", {{{11, 11, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state38 = {
    "one two\r\nabc def", 0, 1, 2, false, false, false, "11", {{{2, 2, 0, 0}, {11, 11, 0, 0}}}};
inline constexpr State state39 = {"e two\r\nc def", 0, 1, 2, true, true, false, "11", {{{0, 0, 0, 0}, {7, 7, 0, 0}}}};
inline constexpr State state40 = {
    "one two\r\nabc def", 0, 1, 2, false, false, true, "11", {{{2, 2, 0, 0}, {11, 11, 0, 0}}}};
inline constexpr State state41 = {"on\r\nab", 0, 1, 2, true, true, false, "11", {{{2, 2, 0, 0}, {6, 6, 0, 0}}}};
inline constexpr State state42 = {"ontwo\r\nabdef", 0, 1, 2, true, true, false, "11", {{{2, 2, 0, 0}, {9, 9, 0, 0}}}};
inline constexpr State state43 = {
    "one two\r\nabc def", 0, 1, 2, false, false, false, "11", {{{1, 3, 0, 0}, {10, 12, 0, 0}}}};
inline constexpr State state44 = {" two\r\n def", 0, 1, 2, true, true, false, "11", {{{0, 0, 0, 0}, {6, 6, 0, 0}}}};
inline constexpr State state45 = {
    "one two\r\nabc def", 0, 1, 2, false, false, true, "11", {{{1, 3, 0, 0}, {10, 12, 0, 0}}}};
inline constexpr State state46 = {"one\r\nabc", 0, 1, 2, true, true, false, "11", {{{3, 3, 0, 0}, {8, 8, 0, 0}}}};
inline constexpr State state47 = {
    "one two\r\nabc def", 0, 1, 2, false, false, true, "11", {{{3, 3, 0, 0}, {10, 12, 0, 0}}}};
inline constexpr State state48 = {
    "one two\r\nabc def", 0, 0, 1, false, false, false, "11", {{{12, 12, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state49 = {"head\r\n  hidden word\r\ntail", 0, 0, 1, false, false, false, "101",
                                  {{{4, 4, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state50 = {"\r\n  hidden word\r\ntail",   0, 0, 1, true, true, false, "111",
                                  {{{0, 0, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state51 = {"head\r\n  hidden word\r\ntail", 0, 0, 1, false, false, true, "111",
                                  {{{4, 4, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state52 = {"headhidden word\r\ntail",     0, 0, 1, true, true, false, "11",
                                  {{{4, 4, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state53 = {"one two", 0, 0, 1, false, false, false, "1", {{{7, 1, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr State state54 = {"one two", 0, 0, 1, false, false, false, "1", {{{1, 1, 0, 0}, {0, 0, 0, 0}}}};
inline constexpr std::array<Fixture, 56> fixtures = {{
    {"empty", "", 0, 0, 0, false, 0, false, state0, state0, state0, state0},
    {"empty", "", 0, 0, 0, false, 1, false, state0, state0, state0, state0},
    {"empty", "", 0, 0, 0, false, 2, false, state0, state0, state0, state0},
    {"empty", "", 0, 0, 0, false, 3, false, state0, state0, state0, state0},
    {"word", "one two", 5, 5, 0, false, 0, true, state1, state2, state3, state2},
    {"word", "one two", 5, 5, 0, false, 1, true, state1, state4, state3, state4},
    {"word", "one two", 5, 5, 0, false, 2, true, state1, state5, state3, state5},
    {"word", "one two", 5, 5, 0, false, 3, true, state1, state4, state3, state4},
    {"indent", " \t word\r\nnext", 3, 3, 0, false, 0, true, state6, state7, state8, state7},
    {"indent", " \t word\r\nnext", 3, 3, 0, false, 1, true, state6, state9, state8, state9},
    {"indent", " \t word\r\nnext", 3, 3, 0, false, 2, true, state6, state7, state8, state7},
    {"indent", " \t word\r\nnext", 3, 3, 0, false, 3, true, state6, state9, state8, state9},
    {"line-start", "first\r\nnext", 7, 7, 0, false, 0, true, state10, state10, state10, state10},
    {"line-start", "first\r\nnext", 7, 7, 0, false, 1, true, state10, state11, state12, state11},
    {"line-start", "first\r\nnext", 7, 7, 0, false, 2, true, state10, state13, state12, state13},
    {"line-start", "first\r\nnext", 7, 7, 0, false, 3, true, state10, state11, state12, state11},
    {"line-end", "first\r\nnext", 5, 5, 0, false, 0, true, state14, state15, state16, state15},
    {"line-end", "first\r\nnext", 5, 5, 0, false, 1, true, state14, state14, state14, state14},
    {"line-end", "first\r\nnext", 5, 5, 0, false, 2, true, state14, state15, state16, state15},
    {"line-end", "first\r\nnext", 5, 5, 0, false, 3, true, state14, state13, state16, state13},
    {"empty-line", "first\r\n\r\nlast", 7, 7, 0, false, 0, true, state17, state17, state17, state17},
    {"empty-line", "first\r\n\r\nlast", 7, 7, 0, false, 1, true, state17, state17, state17, state17},
    {"empty-line", "first\r\n\r\nlast", 7, 7, 0, false, 2, true, state17, state18, state19, state18},
    {"empty-line", "first\r\n\r\nlast", 7, 7, 0, false, 3, true, state17, state20, state19, state20},
    {"mixed-unicode", "中文😀 one\r\nnext\rlast\n", 11, 11, 0, false, 0, true, state21, state22, state23, state22},
    {"mixed-unicode", "中文😀 one\r\nnext\rlast\n", 11, 11, 0, false, 1, true, state21, state24, state23, state24},
    {"mixed-unicode", "中文😀 one\r\nnext\rlast\n", 11, 11, 0, false, 2, true, state21, state25, state23, state25},
    {"mixed-unicode", "中文😀 one\r\nnext\rlast\n", 11, 11, 0, false, 3, true, state21, state24, state23, state24},
    {"reverse", "one two\r\nlast", 7, 1, 0, false, 0, true, state26, state27, state28, state27},
    {"reverse", "one two\r\nlast", 7, 1, 0, false, 1, true, state26, state29, state30, state29},
    {"reverse", "one two\r\nlast", 7, 1, 0, false, 2, true, state26, state31, state31, state31},
    {"reverse", "one two\r\nlast", 7, 1, 0, false, 3, true, state26, state31, state31, state31},
    {"rectangle", "one two\r\nabc def", 1, 11, 1, false, 0, true, state32, state33, state34, state33},
    {"rectangle", "one two\r\nabc def", 1, 11, 1, false, 1, true, state32, state35, state34, state36},
    {"rectangle", "one two\r\nabc def", 1, 11, 1, false, 2, true, state32, state37, state37, state37},
    {"rectangle", "one two\r\nabc def", 1, 11, 1, false, 3, true, state32, state37, state37, state37},
    {"multiple-carets", "one two\r\nabc def", 2, 2, 2, false, 0, true, state38, state39, state40, state39},
    {"multiple-carets", "one two\r\nabc def", 2, 2, 2, false, 1, true, state38, state41, state40, state41},
    {"multiple-carets", "one two\r\nabc def", 2, 2, 2, false, 2, true, state38, state39, state40, state39},
    {"multiple-carets", "one two\r\nabc def", 2, 2, 2, false, 3, true, state38, state42, state40, state42},
    {"multiple-ranges", "one two\r\nabc def", 1, 3, 3, false, 0, true, state43, state44, state45, state44},
    {"multiple-ranges", "one two\r\nabc def", 1, 3, 3, false, 1, true, state43, state46, state47, state46},
    {"multiple-ranges", "one two\r\nabc def", 1, 3, 3, false, 2, true, state43, state48, state48, state48},
    {"multiple-ranges", "one two\r\nabc def", 1, 3, 3, false, 3, true, state43, state48, state48, state48},
    {"folded", "head\r\n  hidden word\r\ntail", 4, 4, 4, false, 0, true, state49, state50, state51, state50},
    {"folded", "head\r\n  hidden word\r\ntail", 4, 4, 4, false, 1, true, state49, state49, state49, state49},
    {"folded", "head\r\n  hidden word\r\ntail", 4, 4, 4, false, 2, true, state49, state50, state51, state50},
    {"folded", "head\r\n  hidden word\r\ntail", 4, 4, 4, false, 3, true, state49, state52, state51, state52},
    {"readonly-caret", "one two", 5, 5, 0, true, 0, true, state1, state1, state1, state1},
    {"readonly-caret", "one two", 5, 5, 0, true, 1, true, state1, state1, state1, state1},
    {"readonly-caret", "one two", 5, 5, 0, true, 2, true, state1, state1, state1, state1},
    {"readonly-caret", "one two", 5, 5, 0, true, 3, true, state1, state1, state1, state1},
    {"readonly-reverse", "one two", 7, 1, 0, true, 0, true, state53, state53, state53, state53},
    {"readonly-reverse", "one two", 7, 1, 0, true, 1, true, state53, state54, state54, state54},
    {"readonly-reverse", "one two", 7, 1, 0, true, 2, true, state53, state54, state54, state54},
    {"readonly-reverse", "one two", 7, 1, 0, true, 3, true, state53, state54, state54, state54},
}};
} // namespace DeleteReference
