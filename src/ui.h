#pragma once
#include "toolkit.h"
#include "language.h"
#include <commctrl.h>
#include <map>
#include <optional>
#include <thread>

namespace toolkit::ui {
constexpr int operation_count=static_cast<int>(Operation::Cut)+1;
enum {LIST=10,ADD,ADDFOLDER,REMOVE,CLEAR,UP,DOWN,TAB,OUTPUT,BROWSE,PASSWORD,RUN,CANCEL,LOG,BAR,HINT,PREVIEW,ABOUT,OPENOUTPUT,LANGUAGE};
struct Field {std::wstring key,initial;int kind;unsigned mask;HWND title{},edit{};std::vector<std::wstring> choices;};
constexpr unsigned mask(Operation o){return 1u<<(int)o;}
extern std::thread worker;
extern std::atomic_bool cancelled;
extern bool busy;
extern UINT dpi;
extern int scroll_range;
extern std::wstring last_output;
extern std::vector<HWND> widgets;
extern std::map<int,HWND> controls;
extern std::optional<Result> displayed_result;
int unit(int);
void refresh_font();
void layout();
void apply_language();
void update_output_preview(bool refresh_default=true);
std::wstring text(HWND);
std::wstring get(const wchar_t*);
int selected(const wchar_t*);
Field& field(const wchar_t*);
Options options();
std::vector<std::wstring> inputs();
std::vector<int> selected_files();
void append_paths(const std::vector<std::wstring>&);
void add_paths(const std::vector<std::wstring>&);
void start();
LRESULT CALLBACK procedure(HWND,UINT,WPARAM,LPARAM);
double number(const std::wstring&);
int integer(const std::wstring&);
std::shared_ptr<const std::wstring> secret(std::wstring);
int run(HINSTANCE);
}
