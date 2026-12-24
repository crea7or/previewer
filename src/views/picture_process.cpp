#include "views/picture_process.h"

#include "core/error.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <new>
#include <string>
#include <vector>

EXTERN_C IMAGE_DOS_HEADER __ImageBase;

namespace previewer {
namespace {

// Next to the DLL, or to the program that contains this code.
[[nodiscard]] std::wstring worker_path()
{
    std::wstring path(32768, L'\0');
    const DWORD length = ::GetModuleFileNameW(reinterpret_cast<HMODULE>(&__ImageBase), path.data(),
                                              static_cast<DWORD>(path.size()));
    if (length == 0 || length >= path.size()) {
        throw_last_error();
    }
    path.resize(length);
    return std::filesystem::path{path}.replace_filename(L"previewer_svg.exe").native();
}

[[nodiscard]] HANDLE create_section(std::size_t size, SECURITY_ATTRIBUTES* security)
{
    const auto bytes = static_cast<std::uint64_t>(size);
    const HANDLE section = ::CreateFileMappingW(INVALID_HANDLE_VALUE, security, PAGE_READWRITE,
                                                static_cast<DWORD>(bytes >> 32U), static_cast<DWORD>(bytes), nullptr);
    if (section == nullptr) {
        throw_last_error();
    }
    return section;
}

[[nodiscard]] void* map(HANDLE section)
{
    void* view = ::MapViewOfFile(section, FILE_MAP_WRITE, 0, 0, 0);
    if (view == nullptr) {
        throw_last_error();
    }
    return view;
}

[[nodiscard]] HANDLE create_event(SECURITY_ATTRIBUTES& security)
{
    const HANDLE event = ::CreateEventW(&security, FALSE, FALSE, nullptr);
    if (event == nullptr) {
        throw_last_error();
    }
    return event;
}

[[nodiscard]] HANDLE create_job(std::size_t memory)
{
    const HANDLE job = ::CreateJobObjectW(nullptr, nullptr);
    if (job == nullptr) {
        throw_last_error();
    }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_PROCESS_MEMORY |
                                              JOB_OBJECT_LIMIT_ACTIVE_PROCESS |
                                              JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION;
    limits.BasicLimitInformation.ActiveProcessLimit = 1;
    limits.ProcessMemoryLimit = memory;
    if (::SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) == FALSE) {
        const DWORD error = ::GetLastError();
        ::CloseHandle(job);
        throw HResultError{HRESULT_FROM_WIN32(error)};
    }
    return job;
}

// Settings for a new process. The values must outlive the list.
class AttributeList {
public:
    explicit AttributeList(DWORD count)
    {
        SIZE_T size = 0;
        ::InitializeProcThreadAttributeList(nullptr, count, 0, &size);
        storage_.resize(size);
        if (::InitializeProcThreadAttributeList(get(), count, 0, &size) == FALSE) {
            throw_last_error();
        }
    }
    ~AttributeList() { ::DeleteProcThreadAttributeList(get()); }
    AttributeList(const AttributeList&) = delete;
    AttributeList& operator=(const AttributeList&) = delete;
    AttributeList(AttributeList&&) = delete;
    AttributeList& operator=(AttributeList&&) = delete;

    template <typename Value>
    void set(DWORD_PTR attribute, Value& value)
    {
        if (::UpdateProcThreadAttribute(get(), 0, attribute, &value, sizeof(value), nullptr, nullptr) == FALSE) {
            throw_last_error();
        }
    }
    [[nodiscard]] LPPROC_THREAD_ATTRIBUTE_LIST get() noexcept
    {
        return reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage_.data());
    }

private:
    std::vector<std::byte> storage_;
};

}  // namespace

PictureProcess::PictureProcess(std::string_view content, PictureLimits limits, PictureKind kind) : limits_{limits}
{
    SECURITY_ATTRIBUTES inherited{.nLength = sizeof(SECURITY_ATTRIBUTES),
                                  .lpSecurityDescriptor = nullptr,
                                  .bInheritHandle = TRUE};
    section_.reset(create_section(content_offset + content.size(), &inherited));
    memory_.reset(map(section_.get()));
    channel_ = ::new (memory_.get()) PictureChannel{.content_size = content.size(), .kind = kind};
    std::memcpy(static_cast<char*>(memory_.get()) + content_offset, content.data(), content.size());
    request_.reset(create_event(inherited));
    reply_.reset(create_event(inherited));
    job_.reset(create_job(limits_.memory));
    launch();
    send(PictureRequest::load);
}

void PictureProcess::launch()
{
    std::array<HANDLE, 3> handles{section_.get(), request_.get(), reply_.get()};
    HANDLE job = job_.get();
    // The worker needs no windows, plug-ins, generated code or child processes.
    DWORD64 mitigations = PROCESS_CREATION_MITIGATION_POLICY_WIN32K_SYSTEM_CALL_DISABLE_ALWAYS_ON |
                          PROCESS_CREATION_MITIGATION_POLICY_EXTENSION_POINT_DISABLE_ALWAYS_ON |
                          PROCESS_CREATION_MITIGATION_POLICY_PROHIBIT_DYNAMIC_CODE_ALWAYS_ON |
                          PROCESS_CREATION_MITIGATION_POLICY_IMAGE_LOAD_NO_REMOTE_ALWAYS_ON |
                          PROCESS_CREATION_MITIGATION_POLICY_IMAGE_LOAD_PREFER_SYSTEM32_ALWAYS_ON;
    DWORD children = PROCESS_CREATION_CHILD_PROCESS_RESTRICTED;
    AttributeList attributes{4};
    attributes.set(PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles);
    attributes.set(PROC_THREAD_ATTRIBUTE_JOB_LIST, job);
    attributes.set(PROC_THREAD_ATTRIBUTE_MITIGATION_POLICY, mitigations);
    attributes.set(PROC_THREAD_ATTRIBUTE_CHILD_PROCESS_POLICY, children);

    const std::wstring path = worker_path();
    std::wstring command = L"previewer_svg";
    for (const HANDLE handle : handles) {
        command += L' ' + std::to_wstring(reinterpret_cast<std::uintptr_t>(handle));
    }
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.lpAttributeList = attributes.get();
    PROCESS_INFORMATION created{};
    if (::CreateProcessW(path.c_str(), command.data(), nullptr, nullptr, TRUE,
                         EXTENDED_STARTUPINFO_PRESENT | DETACHED_PROCESS, nullptr, nullptr, &startup.StartupInfo,
                         &created) == FALSE) {
        throw_last_error();
    }
    ::CloseHandle(created.hThread);
    process_.reset(created.hProcess);
}

void PictureProcess::send(PictureRequest request)
{
    channel_->request = request;
    channel_->status = PictureStatus::working;
    deadline_ = std::chrono::steady_clock::now() + limits_.time;
    state_ = State::working;
    ::SetEvent(request_.get());
}

void PictureProcess::render(const PictureFrame& frame)
{
    if (state_ != State::idle || frame.width <= 0 || frame.height <= 0) {
        return;
    }
    const std::size_t bytes = std::size_t{4} * static_cast<std::size_t>(frame.width) *
                              static_cast<std::size_t>(frame.height);
    if (bytes != pixel_bytes_) {
        pixels_.reset();
        pixel_bytes_ = 0;
        pixel_section_.reset(create_section(bytes, nullptr));
        pixels_.reset(map(pixel_section_.get()));
        pixel_bytes_ = bytes;
    } else {
        std::memset(pixels_.get(), 0, bytes);
    }
    HANDLE copy = nullptr;
    if (::DuplicateHandle(::GetCurrentProcess(), pixel_section_.get(), process_.get(), &copy, FILE_MAP_WRITE, FALSE,
                          0) == FALSE) {
        fail();
        return;
    }
    channel_->pixels = reinterpret_cast<std::uintptr_t>(copy);
    channel_->width = frame.width;
    channel_->height = frame.height;
    channel_->scale = frame.scale;
    channel_->x = frame.x;
    channel_->y = frame.y;
    send(PictureRequest::render);
}

PictureProcess::State PictureProcess::wait(std::chrono::milliseconds timeout)
{
    if (state_ != State::working) {
        return state_;
    }
    const auto now = std::chrono::steady_clock::now();
    const auto left = std::chrono::ceil<std::chrono::milliseconds>(deadline_ - now);
    const auto milliseconds = std::clamp(timeout, std::chrono::milliseconds{0},
                                         std::max(left, std::chrono::milliseconds{0}));
    const std::array<HANDLE, 2> events{reply_.get(), process_.get()};
    const DWORD result = ::WaitForMultipleObjects(static_cast<DWORD>(events.size()), events.data(), FALSE,
                                                  static_cast<DWORD>(milliseconds.count()));
    if (result == WAIT_TIMEOUT) {
        if (std::chrono::steady_clock::now() >= deadline_) {
            fail();
        }
        return state_;
    }
    // Copy first: the worker could change the channel while we look at it.
    const PictureChannel reply = *channel_;
    if (result != WAIT_OBJECT_0 || reply.status != PictureStatus::done) {
        fail();
        return state_;
    }
    if (!image_size_) {
        const auto usable = [](float length) { return std::isfinite(length) && length > 0.0F; };
        if (!usable(reply.image_width) || !usable(reply.image_height)) {
            fail();
            return state_;
        }
        image_size_ = D2D1::SizeF(reply.image_width, reply.image_height);
    }
    state_ = State::idle;
    return state_;
}

void PictureProcess::fail() noexcept
{
    state_ = State::failed;
    job_.reset();
}

}  // namespace previewer
