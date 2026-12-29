#include <gtest/gtest.h>

import std;
import conserv;
import conserv.io;
import conserv.schema;

namespace json = conserv::schema::json;
namespace yaml = conserv::schema::yaml;
using conserv::awaitable;
using conserv::event_loop;
using conserv::schema::default_value;
using conserv::schema::field;
using conserv::schema::field_validation_error;
using conserv::schema::max_recursion_depth;
using conserv::schema::non_empty;
using conserv::schema::schema_error;
using conserv::schema::skip_if_null;


namespace {


struct binary_node_dto {
  std::string                      label;
  std::unique_ptr<binary_node_dto> left{};
  std::shared_ptr<binary_node_dto> right{};
};


struct category_node_dto {
  std::string                    title;
  std::vector<category_node_dto> children{};

  friend bool operator==(const category_node_dto&, const category_node_dto&) = default;
};


struct linked_node_dto {
  int                              val = 0;
  std::unique_ptr<linked_node_dto> next{};
};


class memory_rw_stream final : public conserv::io::rw_stream {
public:
  awaitable<std::size_t> read(std::span<std::byte> buffer) override {
    if (pos_ >= data_.size()) {
      co_return 0;
    }
    const std::size_t n = std::min(buffer.size(), data_.size() - pos_);
    std::memcpy(buffer.data(), data_.data() + pos_, n);
    pos_ += n;
    co_return n;
  }

  awaitable<std::size_t> write(std::span<const std::byte> buffer) override {
    data_.append(reinterpret_cast<const char*>(buffer.data()), buffer.size());
    co_return buffer.size();
  }

  const std::string& str() const noexcept { return data_; }

private:
  std::string data_{};
  std::size_t pos_ = 0;
};


template <typename T>
T run_sync(awaitable<T> coro) {
  event_loop loop;
  std::optional<T> res;
  std::exception_ptr err;
  auto tsk = [&]() -> conserv::task {
    try {
      res.emplace(co_await std::move(coro));
    } catch (...) {
      err = std::current_exception();
    }
    loop.stop();
  };
  loop.spawn(tsk());
  loop.run();
  if (err) std::rethrow_exception(err);
  return std::move(*res);
}


void run_sync(awaitable<void> coro) {
  event_loop loop;
  std::exception_ptr err;
  auto tsk = [&]() -> conserv::task {
    try {
      co_await std::move(coro);
    } catch (...) {
      err = std::current_exception();
    }
    loop.stop();
  };
  loop.spawn(tsk());
  loop.run();
  if (err) std::rethrow_exception(err);
}


} // namespace


template <>
struct conserv::schema::descriptor<binary_node_dto> {
  static constexpr auto fields = std::make_tuple(
    field("label", &binary_node_dto::label, non_empty()),
    field("left",  &binary_node_dto::left,  skip_if_null),
    field("right", &binary_node_dto::right)
  );
};


template <>
struct conserv::schema::descriptor<category_node_dto> {
  static constexpr auto fields = std::make_tuple(
    field("title",    &category_node_dto::title,    non_empty()),
    field("children", &category_node_dto::children, default_value)
  );
};


template <>
struct conserv::schema::descriptor<linked_node_dto> {
  static constexpr auto fields = std::make_tuple(
    field("val",  &linked_node_dto::val),
    field("next", &linked_node_dto::next, skip_if_null)
  );
};


TEST(schema_recursion_test, roundtrips_binary_tree_with_unique_and_shared_ptrs) {
  binary_node_dto root{
    .label = "root",
    .left = std::make_unique<binary_node_dto>(binary_node_dto{
      .label = "left-child",
      .left = std::make_unique<binary_node_dto>(binary_node_dto{
        .label = "left-grandchild",
      }),
      .right = nullptr,
    }),
    .right = std::make_shared<binary_node_dto>(binary_node_dto{
      .label = "right-child",
    }),
  };

  // 1. Синхронный JSON round-trip + проверка skip_if_null на left
  const std::string encoded = json::encode(root, {.pretty = true});
  EXPECT_NE(encoded.find("\"right\": null"), std::string::npos);

  const auto decoded = json::decode<binary_node_dto>(encoded);
  EXPECT_EQ(decoded.label, "root");
  ASSERT_NE(decoded.left, nullptr);
  EXPECT_EQ(decoded.left->label, "left-child");
  ASSERT_NE(decoded.left->left, nullptr);
  EXPECT_EQ(decoded.left->left->label, "left-grandchild");
  EXPECT_EQ(decoded.left->right, nullptr);
  ASSERT_NE(decoded.right, nullptr);
  EXPECT_EQ(decoded.right->label, "right-child");
  EXPECT_EQ(decoded.right->left, nullptr);

  // 2. Потоковый JSON round-trip через io::rw_stream
  memory_rw_stream stream;
  run_sync(json::encode(root, stream));
  const auto streamed = run_sync(json::decode<binary_node_dto>(stream));
  EXPECT_EQ(streamed.label, "root");
  ASSERT_NE(streamed.left, nullptr);
  ASSERT_NE(streamed.left->left, nullptr);
  EXPECT_EQ(streamed.left->left->label, "left-grandchild");
  ASSERT_NE(streamed.right, nullptr);
  EXPECT_EQ(streamed.right->label, "right-child");

  // 3. Десериализация минимального узла без указательных полей и с явным null
  const auto leaf = json::decode<binary_node_dto>(R"({"label": "solo", "right": null})");
  EXPECT_EQ(leaf.label, "solo");
  EXPECT_EQ(leaf.left, nullptr);
  EXPECT_EQ(leaf.right, nullptr);

  // 4. Валидатор на вложенном рекурсивном узле срабатывает корректно
  EXPECT_THROW(
    (void)json::decode<binary_node_dto>(R"({"label": "root", "left": {"label": ""}})"),
    field_validation_error
  );
}


TEST(schema_recursion_test, roundtrips_n_ary_tree_via_vector_in_json_and_yaml) {
  const category_node_dto tree{
    .title = "Electronics",
    .children = {
      {
        .title = "Computers",
        .children = {
          {.title = "Laptops"},
          {.title = "Workstations"},
        },
      },
      {
        .title = "Audio",
        .children = {},
      },
    },
  };

  const std::string json_str = json::encode(tree);
  EXPECT_EQ(json::decode<category_node_dto>(json_str), tree);

  const std::string yaml_str = yaml::encode(tree);
  EXPECT_EQ(yaml::decode<category_node_dto>(yaml_str), tree);
}


TEST(schema_recursion_test, enforces_max_recursion_depth_on_encode_and_decode) {
  // Строим цепочку длиной max_recursion_depth + 2 (превышает допустимый лимит вложенности)
  linked_node_dto head{.val = 0};
  linked_node_dto* tail = &head;
  for (std::size_t i = 1; i <= max_recursion_depth + 2; ++i) {
    tail->next = std::make_unique<linked_node_dto>(linked_node_dto{.val = static_cast<int>(i)});
    tail = tail->next.get();
  }

  // Сериализация слишком глубокого дерева должна выбрасывать schema_error
  EXPECT_THROW((void)json::encode(head), schema_error);

  memory_rw_stream out_stream;
  EXPECT_THROW(run_sync(json::encode(head, out_stream)), schema_error);

  // Десериализация слишком глубокого JSON (синхронная и потоковая) должна выбрасывать schema_error
  std::string deep_json;
  for (std::size_t i = 0; i <= max_recursion_depth + 2; ++i) {
    deep_json.append(R"({"val":1,"next":)");
  }
  deep_json.append("null");
  for (std::size_t i = 0; i <= max_recursion_depth + 2; ++i) {
    deep_json.push_back('}');
  }

  EXPECT_THROW((void)json::decode<linked_node_dto>(deep_json), schema_error);

  memory_rw_stream in_stream;
  run_sync(in_stream.write(std::as_bytes(std::span{deep_json})));
  EXPECT_THROW((void)run_sync(json::decode<linked_node_dto>(in_stream)), schema_error);
}
