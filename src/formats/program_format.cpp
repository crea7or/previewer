// Windows programs and libraries: their properties.

#include "formats/open_content.h"
#include "views/views.h"

#include <array>

namespace previewer {
namespace {

constexpr std::array file_names{FileName{L".exe"}, FileName{L".dll"}};

MakePreview open(const FileType& type, ByteSource& file)
{
    return open_bytes(read_start(file, type.format->max_bytes),
                      [program = read_program(file)](const FileContent&, const std::shared_ptr<Graphics>& graphics) {
                          return program ? make_program_view(*program, graphics) : nullptr;
                      });
}

}  // namespace

constinit const Format program_format{.file_names = file_names,
                                      .max_bytes = mebibyte,  // for the bytes; read_program() reads what it needs
                                      .open = open,
                                      .recognize = is_program};

}  // namespace previewer
