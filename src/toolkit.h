#pragma once
#include <atomic>
#include <memory>
#include <functional>
#include <string>
#include <vector>

namespace toolkit {
enum class Operation { Decrypt, Merge, Extract, Split, Delete, Rotate, Reverse, Booklet, Nup, Numbers, Watermark, Images, Cut };
enum class Parity { All, Odd, Even };
struct Options {
    Operation operation = Operation::Decrypt;
    std::vector<std::wstring> inputs;
    std::wstring output; // External directory for batch/legacy split and decrypt, otherwise a PDF path.
    bool batch_output = false; // output is a directory or {dir} template; empty selects defaults.
    bool recursive = false;
    std::wstring output_name; // Batch filename template, default {name}_output.pdf.
    std::wstring pages; // Empty means all. Split supports semicolon-separated groups.
    // A single task owns the secret, even when the planner copies Options.
    std::shared_ptr<const std::wstring> password;
    std::function<bool()> confirm_plaintext;
    Parity parity = Parity::All;
    int angle = 90;
    int nup = 2;
    bool cut_horizontal = false; // false: left/right; true: top/bottom, in displayed orientation.
    bool strict_crop = false;
    int cut_half = 0; // both, first or second in configured order
    bool cut_reverse = false; // right or bottom half first.
    bool filename_bookmarks = true;
    bool preserve_bookmarks = true;
    bool lines = false;
    bool landscape = true;
    double margin_mm = 0;
    bool enlarge = true;
    int first_page = 1;
    int first_number = 1;
    bool right = false;
    std::wstring number_format = L"{n} / {total}";
    std::wstring text = L"仅供办理业务使用";
    double font_size = 36;
    double opacity = 0.28;
    double text_angle = -45;
    unsigned color = 0x999999; // RGB.
    std::wstring position = L"center"; // center, bottom-center, bottom-right, top-left, top-right.
    bool image_original_size = false;
    bool overwrite = false;
    bool allow_signed = false;
};
struct Diagnostic {
    std::wstring code;
    std::wstring input;
    std::wstring message;
    bool operator==(const Diagnostic&) const = default;
};
struct Result {
    std::vector<Diagnostic> diagnostics;
    int succeeded = 0;
    int failed = 0;
    bool cancelled = false;
    std::vector<std::wstring> outputs;
    std::vector<bool> output_encrypted; // Parallel to committed outputs.
    std::vector<std::wstring> warnings;
    std::vector<std::wstring> errors;
};
using Progress = std::function<void(int, int, const std::wstring&)>;
// Physical 1-based page numbers. Strict validation; ordered ranges and comma lists;
// spaces accepted; bounds checked. No duplicate pages. Parity uses original page index.
std::vector<int> select_pages(const std::wstring&, int total, Parity = Parity::All, std::atomic_bool* cancel = nullptr);
// Validation and execution failures are recorded in Result. All output files are
// committed atomically; cancelling a batch retains already committed results.
Result execute(const Options&, std::atomic_bool& cancel, const Progress& = {});
std::vector<std::wstring> expand_inputs(const std::vector<std::wstring>&, Operation, bool recursive = false, Result* issues = nullptr, std::atomic_bool* cancel = nullptr);
std::wstring planned_output(const Options&, const std::wstring& input, bool multiple);
std::wstring split_filename(const std::wstring& stem, bool grouped, size_t index);
unsigned parse_color(const std::wstring&);
std::wstring output_filename(std::wstring pattern, const std::wstring& input);
std::wstring default_output(const std::vector<std::wstring>&, Operation);
std::wstring utf8_to_wide(const std::string&);
std::string wide_to_utf8(const std::wstring&);
}
