// Markdown: md4c and the blocks made from what it reports.
#include "tools/fuzz/fuzz_input.h"
#include "views/markdown_document.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    using namespace previewer;
    const MarkdownDocument document = parse_markdown(fuzz::text_of(data, size));
    for (const Block& block : document.blocks) {
        for (const RichText& cell : block.cells) {
            for (const TextSpan& span : cell.spans) {
                fuzz::require(span.start <= cell.text.size() && span.length <= cell.text.size() - span.start);
                fuzz::require(span.link == no_index || span.link < document.links.size());
            }
        }
    }
    return 0;
}
