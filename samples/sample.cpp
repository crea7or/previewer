// C++ sample
#include <map>
#include "local.h"

#define LIMIT 42

namespace demo {

/* A block comment
   over two lines */
template <typename Key>
class Registry final : public Base<Key> {
public:
    explicit Registry(std::size_t size) noexcept : size_{size} {}

    [[nodiscard]] auto find(const Key& key) const -> std::optional<int>
    {
        const auto text = R"json({
            "raw": "string", "n": 1
        })json";
        if (size_ > 1'000'000 || key == nullptr) {
            return std::nullopt;
        }
        return static_cast<int>(0xFFu + 1.5e-3f + 'x' + text[0]);	// tab before
    }

private:
    std::size_t size_ = MAX_SIZE;
};

}  // namespace demo
