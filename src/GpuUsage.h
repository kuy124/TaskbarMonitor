#pragma once
#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>
#include <vector>

// Processes share engines; independent engines and adapters run in parallel.
class GpuUsage {
    struct Entry { std::wstring key; double sum; };
    std::vector<Entry> engines;
    size_t count = 0;
public:
    void Reset() { count = 0; }

    void Add(const wchar_t* instance, double usage) {
        // One valid counter distinguishes idle from unavailable. Further zeros cannot change the maximum.
        if (count && usage == 0.0) return;
        if (!instance || !std::isfinite(usage) || usage < 0.0) return;
        std::wstring_view name(instance);
        size_t gpu = name.find(L"luid_");
        if (gpu == std::wstring_view::npos) return;
        size_t physical = name.find(L"_phys_", gpu);
        size_t engine = name.find(L"_eng_", gpu);
        if (physical == std::wstring_view::npos || engine == std::wstring_view::npos || physical >= engine) return;
        size_t end = name.find(L'_', engine + 5);
        if (end == std::wstring_view::npos) end = name.size();
        if (end == engine + 5 || !std::all_of(name.begin() + engine + 5, name.begin() + end,
                [](wchar_t c) { return c >= L'0' && c <= L'9'; })) return;
        std::wstring_view key = name.substr(gpu, end - gpu);
        for (size_t i = 0; i < count; ++i) {
            if (engines[i].key == key) {
                engines[i].sum += usage;
                return;
            }
        }
        if (count < engines.size()) {
            engines[count].key.assign(key);
            engines[count].sum = usage;
        } else {
            engines.push_back({std::wstring(key), usage});
        }
        ++count;
    }

    double Usage() const {
        double busiest = -1.0;
        for (size_t i = 0; i < count; ++i) busiest = std::max(busiest, engines[i].sum);
        return std::min(100.0, busiest);
    }
};
