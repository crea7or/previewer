// Shows a ProgramFile as headings and tables, with the view for Markdown.

#include "views/markdown_document.h"
#include "views/views.h"

#include <utility>

namespace previewer {
namespace {

constexpr std::size_t longest_cell = 2'000;  // characters; a cell is laid out as a whole

class ReportBuilder {
public:
    void add_heading(std::uint8_t level, std::wstring text)
    {
        Block& block = add_block(BlockKind::heading, 22.0F);
        block.level = level;
        block.color = ThemeColor::heading;
        block.cells.push_back(RichText{.text = std::move(text)});
    }

    void add_note(std::wstring text)
    {
        Block& block = add_block(BlockKind::paragraph, 10.0F);
        block.color = ThemeColor::muted;
        block.cells.push_back(RichText{.text = std::move(text)});
    }

    void begin_table(std::uint32_t columns)
    {
        document_.tables.push_back(
            Table{.first_row = static_cast<std::uint32_t>(document_.blocks.size()), .columns = columns});
    }

    void add_row(std::vector<RichText> cells, bool header = false)
    {
        Table& table = document_.tables.back();
        Block& row = add_block(BlockKind::table_row, table.row_count == 0 ? 12.0F : 0.0F);
        row.table = static_cast<std::uint32_t>(document_.tables.size() - 1);
        row.continues = table.row_count > 0;
        row.header = header;
        row.cells = std::move(cells);
        ++table.row_count;
    }

    [[nodiscard]] MarkdownDocument take() { return std::move(document_); }

private:
    Block& add_block(BlockKind kind, float space_before)
    {
        Block& block = document_.blocks.emplace_back();
        block.kind = kind;
        block.space_before = document_.blocks.size() == 1 ? 0.0F : space_before;
        return block;
    }

    MarkdownDocument document_;
};

[[nodiscard]] RichText cell(std::wstring text, Alignment alignment = Alignment::left)
{
    return RichText{.text = std::move(text), .alignment = alignment};
}

[[nodiscard]] std::wstring hexadecimal(std::uint32_t value)
{
    constexpr std::wstring_view digits = L"0123456789ABCDEF";
    std::wstring text;
    do {
        text.insert(text.begin(), digits[value % 16]);
        value /= 16;
    } while (value != 0);
    return L"0x" + text;
}

void add_properties(ReportBuilder& report, const wchar_t* title, const std::vector<ProgramProperty>& properties)
{
    report.add_heading(2, title);
    report.begin_table(2);
    for (const ProgramProperty& property : properties) {
        report.add_row({cell(property.name), cell(property.value)});
    }
}

void add_sections(ReportBuilder& report, const std::vector<ProgramSection>& sections)
{
    if (sections.empty()) {
        return;
    }
    report.add_heading(2, L"Sections");
    report.begin_table(5);
    report.add_row({cell(L"Name"), cell(L"Address", Alignment::right), cell(L"Size in memory", Alignment::right),
                    cell(L"Size in file", Alignment::right), cell(L"Access")},
                   true);
    for (const ProgramSection& section : sections) {
        std::wstring access;
        const auto add = [&access](bool allowed, const wchar_t* name) {
            if (allowed) {
                access += access.empty() ? L"" : L", ";
                access += name;
            }
        };
        add(section.readable, L"read");
        add(section.writable, L"write");
        add(section.executable, L"execute");
        report.add_row({cell(section.name), cell(hexadecimal(section.address), Alignment::right),
                        cell(std::to_wstring(section.memory_size), Alignment::right),
                        cell(std::to_wstring(section.file_size), Alignment::right), cell(std::move(access))});
    }
}

void add_imports(ReportBuilder& report, const ProgramFile& program)
{
    if (program.imports.empty()) {
        return;
    }
    report.add_heading(2, L"Imports");
    report.begin_table(2);
    report.add_row({cell(L"Library"), cell(L"Functions")}, true);
    for (const ImportedLibrary& library : program.imports) {
        std::wstring name = library.name + (library.delayed ? L" (when needed)" : L"");
        std::wstring functions;
        for (const std::wstring& function : library.functions) {
            if (functions.size() + function.size() > longest_cell) {
                report.add_row({cell(std::exchange(name, {})), cell(std::exchange(functions, {}))});
            }
            functions += functions.empty() ? L"" : L", ";
            functions += function;
        }
        report.add_row({cell(std::move(name)), cell(std::move(functions))});
    }
    if (program.more_imports) {
        report.add_note(L"The program uses more functions. Only the first ones are shown.");
    }
}

void add_exports(ReportBuilder& report, const ProgramFile& program)
{
    if (program.exports.empty()) {
        return;
    }
    report.add_heading(2, L"Exports");
    report.begin_table(2);
    report.add_row({cell(L"Number", Alignment::right), cell(L"Function")}, true);
    for (const ExportedFunction& function : program.exports) {
        std::wstring name = function.name.empty() ? L"(no name)" : function.name;
        if (!function.forwarded.empty()) {
            name += L" \x2192 " + function.forwarded;
        }
        report.add_row({cell(std::to_wstring(function.number), Alignment::right), cell(std::move(name))});
    }
    if (program.more_exports) {
        report.add_note(L"The program has more functions. Only the first ones are shown.");
    }
}

void add_resources(ReportBuilder& report, const std::vector<ProgramResource>& resources)
{
    if (resources.empty()) {
        return;
    }
    report.add_heading(2, L"Resources");
    report.begin_table(2);
    report.add_row({cell(L"Type"), cell(L"Number", Alignment::right)}, true);
    for (const ProgramResource& resource : resources) {
        report.add_row({cell(resource.type), cell(std::to_wstring(resource.count), Alignment::right)});
    }
}

}  // namespace

std::unique_ptr<DocumentView> make_program_view(const ProgramFile& program, std::shared_ptr<Graphics> graphics)
{
    ReportBuilder report;
    if (!program.title.empty()) {
        report.add_heading(1, program.title);
    }
    if (program.is_incomplete) {
        report.add_note(L"This program is too large to be read completely. Some names and functions are missing.");
    }
    add_properties(report, L"General", program.properties);
    add_properties(report, L"Protection", program.protection);
    add_sections(report, program.sections);
    add_resources(report, program.resources);
    add_imports(report, program);
    add_exports(report, program);
    return make_document_view(report.take(), std::move(graphics));
}

}  // namespace previewer
