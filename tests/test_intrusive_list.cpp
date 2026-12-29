#include <gtest/gtest.h>

import std;
import conserv;

using namespace conserv;


namespace {


struct test_item : intrusive_list_hook<> {
  int value;
  explicit test_item(int v) noexcept : value(v) {}
};


// Структура, участвующая одновременно в двух независимых списках через теги
struct tag_a {};
struct tag_b {};

struct multi_item
  : intrusive_list_hook<tag_a>
  , intrusive_list_hook<tag_b> {
  int id;
  explicit multi_item(int i) noexcept : id(i) {}
};


} // namespace


TEST(intrusive_list_test, empty_by_default) {
  intrusive_list<test_item> list;
  EXPECT_TRUE(list.empty());
  EXPECT_EQ(std::ranges::distance(list), 0);
  EXPECT_EQ(list.begin(), list.end());
  EXPECT_EQ(list.cbegin(), list.cend());
}


TEST(intrusive_list_test, push_front_back_and_pop) {
  intrusive_list<test_item> list;
  test_item a{1}, b{2}, c{3};

  list.push_back(b);  // [2]
  list.push_front(a); // [1, 2]
  list.push_back(c);  // [1, 2, 3]

  EXPECT_FALSE(list.empty());
  EXPECT_EQ(std::ranges::distance(list), 3);
  EXPECT_EQ(list.front().value, 1);
  EXPECT_EQ(list.back().value, 3);
  EXPECT_TRUE(a.is_linked());
  EXPECT_TRUE(b.is_linked());
  EXPECT_TRUE(c.is_linked());

  list.pop_front(); // [2, 3]
  EXPECT_FALSE(a.is_linked());
  EXPECT_EQ(std::ranges::distance(list), 2);
  EXPECT_EQ(list.front().value, 2);

  list.pop_back(); // [2]
  EXPECT_FALSE(c.is_linked());
  EXPECT_EQ(std::ranges::distance(list), 1);
  EXPECT_EQ(list.back().value, 2);

  list.pop_front(); // []
  EXPECT_FALSE(b.is_linked());
  EXPECT_TRUE(list.empty());
  EXPECT_EQ(std::ranges::distance(list), 0);
}


TEST(intrusive_list_test, bidirectional_iteration_and_ranges) {
  intrusive_list<test_item> list;
  test_item a{10}, b{20}, c{30};
  list.push_back(a);
  list.push_back(b);
  list.push_back(c);

  // Прямой проход через std::ranges
  std::vector<int> forward;
  for (const auto& item : list) {
    forward.push_back(item.value);
  }
  EXPECT_EQ(forward, (std::vector<int>{10, 20, 30}));

  // Обратный проход
  std::vector<int> backward;
  for (auto it = list.end(); it != list.begin();) {
    --it;
    backward.push_back(it->value);
  }
  EXPECT_EQ(backward, (std::vector<int>{30, 20, 10}));

  // Проверка конверсии iterator -> const_iterator
  const auto& const_list = list;
  intrusive_list<test_item>::const_iterator cit = list.begin();
  EXPECT_EQ(cit, const_list.cbegin());
  EXPECT_EQ(cit->value, 10);
}


TEST(intrusive_list_test, insert_and_erase_during_iteration) {
  intrusive_list<test_item> list;
  test_item a{1}, b{2}, c{3}, d{4};
  list.push_back(a);
  list.push_back(c);

  // Вставка b перед c -> [1, 2, 3]
  auto it_c = std::next(list.begin());
  auto it_b = list.insert(it_c, b);
  EXPECT_EQ(it_b->value, 2);
  EXPECT_EQ(std::ranges::distance(list), 3);

  // Вставка d в конец -> [1, 2, 3, 4]
  list.insert(list.end(), d);
  EXPECT_EQ(std::ranges::distance(list), 4);

  // Удаление чётных элементов во время обхода
  for (auto it = list.begin(); it != list.end();) {
    if (it->value % 2 == 0) {
      it = list.erase(it);
    } else {
      ++it;
    }
  }

  EXPECT_EQ(std::ranges::distance(list), 2);
  EXPECT_EQ(list.front().value, 1);
  EXPECT_EQ(list.back().value, 3);
  EXPECT_FALSE(b.is_linked());
  EXPECT_FALSE(d.is_linked());
}


TEST(intrusive_list_test, relinking_already_linked_item_moves_it) {
  intrusive_list<test_item> list1;
  intrusive_list<test_item> list2;
  test_item a{1}, b{2};

  list1.push_back(a);
  list1.push_back(b);

  // Перемещение элемента a из list1 в list2 через push_back
  list2.push_back(a);
  EXPECT_EQ(std::ranges::distance(list1), 1);
  EXPECT_EQ(list1.front().value, 2);
  EXPECT_EQ(std::ranges::distance(list2), 1);
  EXPECT_EQ(list2.front().value, 1);
  EXPECT_TRUE(a.is_linked());
}


TEST(intrusive_list_test, auto_unlink_on_item_destruction) {
  intrusive_list<test_item> list;
  test_item a{1}, c{3};
  list.push_back(a);

  {
    test_item b{2};
    list.push_back(b);
    list.push_back(c);
    EXPECT_EQ(std::ranges::distance(list), 3);
  } // b разрушается и должен автоматически вырезаться из списка

  EXPECT_EQ(std::ranges::distance(list), 2);
  EXPECT_EQ(list.front().value, 1);
  EXPECT_EQ(list.back().value, 3);
}


TEST(intrusive_list_test, item_copy_and_move_create_unlinked_hooks) {
  intrusive_list<test_item> list;
  test_item a{42};
  list.push_back(a);
  EXPECT_TRUE(a.is_linked());

  // Копирование элемента не должно привязывать копию к списку
  test_item copy_a = a;
  EXPECT_FALSE(copy_a.is_linked());
  EXPECT_EQ(copy_a.value, 42);
  EXPECT_EQ(std::ranges::distance(list), 1);

  // Перемещение элемента создаёт непривязанный объект, а исходный остаётся в списке (или открепляется при присваивании)
  test_item moved_a = std::move(a);
  EXPECT_FALSE(moved_a.is_linked());
  EXPECT_EQ(moved_a.value, 42);
}


TEST(intrusive_list_test, move_constructor_and_move_assignment) {
  intrusive_list<test_item> list1;
  test_item a{1}, b{2};
  list1.push_back(a);
  list1.push_back(b);

  // Конструктор перемещения
  intrusive_list<test_item> list2(std::move(list1));
  EXPECT_TRUE(list1.empty());
  EXPECT_EQ(std::ranges::distance(list2), 2);
  EXPECT_EQ(list2.front().value, 1);
  EXPECT_EQ(list2.back().value, 2);

  // Перемещающее присваивание
  intrusive_list<test_item> list3;
  test_item x{99};
  list3.push_back(x);

  list3 = std::move(list2);
  EXPECT_FALSE(x.is_linked());
  EXPECT_TRUE(list2.empty());
  EXPECT_EQ(std::ranges::distance(list3), 2);
  EXPECT_EQ(list3.front().value, 1);
  EXPECT_EQ(list3.back().value, 2);
}


TEST(intrusive_list_test, clear_and_destructor_unlink_items) {
  test_item a{1}, b{2};
  {
    intrusive_list<test_item> list;
    list.push_back(a);
    list.push_back(b);
    EXPECT_TRUE(a.is_linked());
    EXPECT_TRUE(b.is_linked());
  }
  // После разрушения списка узлы должны быть автоматически откреплены
  EXPECT_FALSE(a.is_linked());
  EXPECT_FALSE(b.is_linked());
}


TEST(intrusive_list_test, multi_tag_membership) {
  intrusive_list<multi_item, tag_a> list_a;
  intrusive_list<multi_item, tag_b> list_b;

  multi_item item1{100}, item2{200};

  list_a.push_back(item1);
  list_a.push_back(item2);

  list_b.push_front(item1);
  list_b.push_front(item2);

  EXPECT_EQ(list_a.front().id, 100);
  EXPECT_EQ(list_a.back().id, 200);

  EXPECT_EQ(list_b.front().id, 200);
  EXPECT_EQ(list_b.back().id, 100);

  list_a.pop_front();
  EXPECT_FALSE((static_cast<intrusive_list_hook<tag_a>&>(item1).is_linked()));
  EXPECT_TRUE((static_cast<intrusive_list_hook<tag_b>&>(item1).is_linked()));
  EXPECT_EQ(std::ranges::distance(list_b), 2);
}
