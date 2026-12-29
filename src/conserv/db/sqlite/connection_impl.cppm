module;

#include <sqlite3.h>

module conserv.db.sqlite:connection_impl;

import std;
import conserv;
import :connection;


namespace conserv::db::sqlite::detail {


struct connection_impl {
  sqlite3*              db       = nullptr;
  thread_pool_executor* executor = &thread_pool_executor::global();
  semaphore             access_gate{1};

  ~connection_impl() {
    if (db != nullptr) {
      sqlite3_close_v2(db);
      db = nullptr;
    }
  }
};


} // namespace conserv::db::sqlite::detail
