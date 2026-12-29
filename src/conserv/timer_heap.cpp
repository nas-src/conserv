module conserv;

import std;
import :timer_heap;


namespace conserv::detail {


wait_result timer_node::consume_result() noexcept {
  const wait_result result = [this] {
    switch (phase.exchange(phase::idle)) {
    case phase::cancelled:
    case phase::fired_cancelled:
      return wait_result::cancelled;
    default:
      // fired — штатное срабатывание; idle/dead — не был зарегистрирован
      // либо уже потреблён: трактуем как completed (мягкая защита от
      // повторного вызова).
      return wait_result::completed;
    }
  }();
  decided.store(false); // Сброс арбитра для повторной регистрации.
  return result;
}


bool timer_heap::push(timer_node& node) {
  if (node.linked) {
    return false;
  }
  heap_.push_back(&node); // Сильная гарантия: при выбросе узел остаётся незарегистрированным.
  node.linked = true;
  node.index = heap_.size() - 1;
  sift_up(node.index);
  return true;
}


bool timer_heap::erase(timer_node& node) noexcept {
  if (!node.linked) {
    return false;
  }
  detach_at(node.index);
  return true;
}


timer_node* timer_heap::pop_expired(timer_node::time_point now) noexcept {
  if (heap_.empty() || heap_.front()->deadline > now) {
    return nullptr;
  }
  timer_node* front = heap_.front();
  detach_at(0);
  return front;
}


bool timer_heap::is_front(const timer_node& node) const noexcept {
  return !heap_.empty() && heap_.front() == &node;
}


timer_node::time_point timer_heap::next_deadline() const noexcept {
  return heap_.front()->deadline;
}


bool timer_heap::empty() const noexcept {
  return heap_.empty();
}


std::size_t timer_heap::size() const noexcept {
  return heap_.size();
}


void timer_heap::clear() noexcept {
  for (timer_node* node : heap_) {
    node->linked = false;
  }
  heap_.clear();
}


void timer_heap::detach_at(std::size_t index) noexcept {
  timer_node& node = *heap_[index];
  node.linked = false;

  const std::size_t last = heap_.size() - 1;
  if (index != last) {
    timer_node* moved = heap_[last];
    heap_[index] = moved;
    moved->index = index;
    heap_.pop_back();
    // Перемещённый элемент может нарушить порядок и вниз, и вверх.
    sift_down(index);
    sift_up(index);
  } else {
    heap_.pop_back();
  }
}


void timer_heap::sift_up(std::size_t index) noexcept {
  timer_node* node = heap_[index];
  while (index > 0) {
    const std::size_t parent = (index - 1) / 2;
    if (!(node->deadline < heap_[parent]->deadline)) {
      break;
    }
    heap_[index] = heap_[parent];
    heap_[index]->index = index;
    index = parent;
  }
  heap_[index] = node;
  node->index = index;
}


void timer_heap::sift_down(std::size_t index) noexcept {
  timer_node* node = heap_[index];
  const std::size_t size = heap_.size();
  for (;;) {
    std::size_t child = index * 2 + 1;
    if (child >= size) {
      break;
    }
    if (child + 1 < size && heap_[child + 1]->deadline < heap_[child]->deadline) {
      ++child;
    }
    if (!(heap_[child]->deadline < node->deadline)) {
      break;
    }
    heap_[index] = heap_[child];
    heap_[index]->index = index;
    index = child;
  }
  heap_[index] = node;
  node->index = index;
}


} // namespace conserv::detail