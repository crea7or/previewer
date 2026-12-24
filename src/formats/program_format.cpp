// Windows programs and libraries: their properties.

#include "formats/open_content.h"
#include "views/views.h"

#include <array>

namespace previewer {
namespace {

constexpr std::array file_names{FileName{L".exe"}, FileName{L".dll"}};

[[nodiscard]] bool is_program(std::span<const std::byte> bytes)
{
    MemorySource source{bytes};
    return read_program(source).has_value();
}

Preview open(OpenRequest request)
{
    MemorySource source{request.content.bytes};
    const auto program = request.program ? std::move(request.program) : read_program(source);
    auto view = program ? make_program_view(*program, request.graphics) : nullptr;
    return open_bytes(std::move(request), std::move(view));
}

}  // namespace

constinit const Format program_format{.file_names = file_names,
                                      .max_bytes = mebibyte,  // for the bytes; read_program() reads what it needs
                                      .open = open,
                                      .recognize = is_program};

}  // namespace previewer
