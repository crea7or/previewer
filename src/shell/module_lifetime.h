#pragma once
// Counts live COM objects so that DllCanUnloadNow can answer.

#include <atomic>

namespace previewer {

class ModuleReference {
public:
    ModuleReference() noexcept { ++count_; }
    ~ModuleReference() { --count_; }
    ModuleReference(const ModuleReference&) = delete;
    ModuleReference& operator=(const ModuleReference&) = delete;
    ModuleReference(ModuleReference&&) = delete;
    ModuleReference& operator=(ModuleReference&&) = delete;

    static void add() noexcept { ++count_; }
    static void release() noexcept { --count_; }
    [[nodiscard]] static bool any() noexcept { return count_.load() != 0; }

private:
    static inline std::atomic<long> count_{0};
};

}  // namespace previewer
