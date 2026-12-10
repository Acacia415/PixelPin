#include "annotation_internal.hpp"

namespace pixelpin::core::annotations {

void History::apply(Items& items, std::size_t index, std::size_t eraseCount, const Items& inserted) {
    auto copy = inserted;
    const auto required = items.size() - eraseCount + copy.size();
    if (required > items.capacity())
        items.reserve(std::max(required, items.capacity() + items.capacity() / 2 + 1));
    const auto start = items.begin() + static_cast<std::ptrdiff_t>(index);
    const auto position = items.erase(start, start + static_cast<std::ptrdiff_t>(eraseCount));
    items.insert(position, std::make_move_iterator(copy.begin()), std::make_move_iterator(copy.end()));
}

void History::commit(Items& items, Edit edit) {
    if (cursor_ == changes_.capacity()) changes_.reserve(cursor_ + cursor_ / 2 + 1);
    apply(items, edit.index, edit.before.size(), edit.after);
    changes_.resize(cursor_);
    changes_.push_back(std::move(edit));
    ++cursor_;
}

void History::insert(Items& items, AnnotationPrimitive item) {
    commit(items, {items.size(), {}, {std::move(item)}});
}

void History::replace(Items& items, std::size_t index, AnnotationPrimitive item) {
    commit(items, {index, {items[index]}, {std::move(item)}});
}

void History::erase(Items& items, std::size_t index) {
    commit(items, {index, {items[index]}, {}});
}

void History::clear(Items& items) {
    commit(items, {0, items, {}});
}

bool History::discardLastInsertion(Items& items) {
    if (items.empty() || canRedo()) return false;
    const auto id = items.back().id;
    for (std::size_t index = cursor_; index > 0; --index) {
        const auto& edit = changes_[index - 1];
        if (edit.index != items.size() - 1 || edit.after.size() != 1 || edit.after.front().id != id)
            return false;
        if (edit.before.empty()) {
            items.pop_back();
            cursor_ = index - 1;
            changes_.resize(cursor_);
            return true;
        }
        if (edit.before.size() != 1 || edit.before.front().id != id) return false;
    }
    return false;
}

bool History::undo(Items& items) {
    if (!canUndo()) return false;
    const auto& edit = changes_[cursor_ - 1];
    apply(items, edit.index, edit.after.size(), edit.before);
    --cursor_;
    return true;
}

bool History::redo(Items& items) {
    if (!canRedo()) return false;
    const auto& edit = changes_[cursor_];
    apply(items, edit.index, edit.before.size(), edit.after);
    ++cursor_;
    return true;
}

}  // namespace pixelpin::core::annotations
