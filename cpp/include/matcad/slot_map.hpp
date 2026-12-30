#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

namespace matcad {

/// Generational arena key eliminating dangling pointers / ABA bugs in half-edge and scene graphs.
template <typename Tag>
struct SlotKey {
    uint32_t index = 0;
    uint32_t generation = 0;

    constexpr bool is_null() const noexcept { return generation == 0; }
    constexpr explicit operator bool() const noexcept { return generation != 0; }
    constexpr bool operator==(const SlotKey& o) const noexcept = default;
    constexpr bool operator<(const SlotKey& o) const noexcept {
        return index != o.index ? index < o.index : generation < o.generation;
    }

    uint64_t raw() const noexcept {
        return (static_cast<uint64_t>(generation) << 32) | static_cast<uint64_t>(index);
    }
    static constexpr SlotKey from_raw(uint64_t bits) noexcept {
        return {static_cast<uint32_t>(bits & 0xFFFFFFFFull), static_cast<uint32_t>(bits >> 32)};
    }
};

/// Contiguous generational arena container analogous to Rust's `slotmap::SlotMap`.
template <typename Tag, typename T>
class SlotMap {
public:
    using Key = SlotKey<Tag>;

    struct Slot {
        T value{};
        uint32_t generation = 1;
        bool alive = false;
    };

    SlotMap() = default;

    Key insert(T value) {
        if (!free_list_.empty()) {
            uint32_t idx = free_list_.back();
            free_list_.pop_back();
            auto& s = slots_[idx];
            s.value = std::move(value);
            s.alive = true;
            ++size_;
            return Key{idx, s.generation};
        }
        uint32_t idx = static_cast<uint32_t>(slots_.size());
        slots_.push_back(Slot{std::move(value), 1, true});
        ++size_;
        return Key{idx, 1};
    }

    bool erase(Key key) {
        if (!contains(key)) return false;
        auto& s = slots_[key.index];
        s.alive = false;
        s.generation = (s.generation + 1 == 0) ? 1 : (s.generation + 1);
        free_list_.push_back(key.index);
        --size_;
        return true;
    }

    Key restore(Key key, T value) {
        if (key.generation != 0 && key.index < slots_.size() && !slots_[key.index].alive) {
            auto& s = slots_[key.index];
            s.value = std::move(value);
            s.generation = key.generation;
            s.alive = true;
            if (auto it = std::find(free_list_.begin(), free_list_.end(), key.index);
                it != free_list_.end()) {
                free_list_.erase(it);
            }
            ++size_;
            return key;
        }
        return insert(std::move(value));
    }

    bool contains(Key key) const noexcept {
        return key.generation != 0 && key.index < slots_.size() &&
               slots_[key.index].alive && slots_[key.index].generation == key.generation;
    }

    T* get(Key key) noexcept {
        return contains(key) ? &slots_[key.index].value : nullptr;
    }
    const T* get(Key key) const noexcept {
        return contains(key) ? &slots_[key.index].value : nullptr;
    }

    T& operator[](Key key) { return slots_[key.index].value; }
    const T& operator[](Key key) const { return slots_[key.index].value; }

    size_t size() const noexcept { return size_; }
    size_t slot_count() const noexcept { return slots_.size(); }
    bool empty() const noexcept { return size_ == 0; }
    void reserve(size_t n) { slots_.reserve(n); }
    void clear() {
        slots_.clear();
        free_list_.clear();
        size_ = 0;
    }

    std::vector<Key> keys() const {
        std::vector<Key> out;
        out.reserve(size_);
        for (uint32_t i = 0; i < slots_.size(); ++i) {
            if (slots_[i].alive) out.push_back(Key{i, slots_[i].generation});
        }
        return out;
    }

    template <typename Fn>
    void for_each(Fn&& fn) {
        for (uint32_t i = 0; i < slots_.size(); ++i) {
            if (slots_[i].alive) fn(Key{i, slots_[i].generation}, slots_[i].value);
        }
    }

    template <typename Fn>
    void for_each(Fn&& fn) const {
        for (uint32_t i = 0; i < slots_.size(); ++i) {
            if (slots_[i].alive) fn(Key{i, slots_[i].generation}, slots_[i].value);
        }
    }

private:
    std::vector<Slot> slots_;
    std::vector<uint32_t> free_list_;
    size_t size_ = 0;
};

} // namespace matcad

template <typename Tag>
struct std::hash<matcad::SlotKey<Tag>> {
    size_t operator()(const matcad::SlotKey<Tag>& k) const noexcept {
        return std::hash<uint64_t>{}(k.raw());
    }
};
