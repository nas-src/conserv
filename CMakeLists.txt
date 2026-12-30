cmake_minimum_required(VERSION 3.30)

if(CMAKE_VERSION VERSION_GREATER_EQUAL "4.4")
  set(CMAKE_EXPERIMENTAL_CXX_IMPORT_STD "f35a9ac6-8463-4d38-8eec-5d6008153e7d")
elseif(CMAKE_VERSION VERSION_GREATER_EQUAL "4.3")
  set(CMAKE_EXPERIMENTAL_CXX_IMPORT_STD "451f2fe2-a8a2-47c3-bc32-94786d8fc91b")
elseif(CMAKE_VERSION VERSION_GREATER_EQUAL "4.0")
  set(CMAKE_EXPERIMENTAL_CXX_IMPORT_STD "d0edc3af-4c50-42ea-a356-e2862fe7a444")
else()
  set(CMAKE_EXPERIMENTAL_CXX_IMPORT_STD "0e5b6991-d74f-4b3d-a41c-cf096e0b2508")
endif()

set(CMAKE_CXX_MODULE_STD 1)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

project(conserv
  VERSION 0.1.0
  LANGUAGES CXX
)

include(CTest)

option(CONSERV_WITH_SQLITE "Enable SQLite database driver (conserv.db.sqlite)" OFF)
option(CONSERV_WITH_TLS "Enable OpenSSL TLS backend for conserv.tls" OFF)

if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  add_compile_options(-Wno-reserved-module-identifier)
endif()

set(CONSERV_WARNING_FLAGS
  -Wall
  -Wextra
  -Wpedantic
#  -Weverything
  -Wshadow                # Перекрытие переменных в областях видимости
  -Wnon-virtual-dtor      # Классы с виртуальными функциями без виртуального деструктора
  -Wold-style-cast        # Запрет C-style кастов (int)x
  -Wcast-align            # Потенциально опасное приведение указателей с разным выравниванием
  -Wunused                # Любые неиспользуемые сущности
  -Woverloaded-virtual    # Скрытие виртуальных функций базового класса
  -Wconversion            # Неявные преобразования типов с потерей точности/знака
  -Wsign-conversion       # Неявные преобразования между signed и unsigned
  -Wnull-dereference      # Потенциальное разыменование nullptr
  -Wdouble-promotion      # Неявное расширение float до double
  -Wformat=2              # Строгая проверка форматных строк (printf и аналоги)
  -Wimplicit-fallthrough  # Отсутствие [[fallthrough]] или break в switch
)

if(CONSERV_WITH_SQLITE)
  find_package(SQLite3 REQUIRED)
endif()

if(CONSERV_WITH_TLS)
  find_package(OpenSSL 3.0 REQUIRED)
endif()

add_subdirectory(src)
if(BUILD_TESTING)
  add_subdirectory(tests)
endif()
