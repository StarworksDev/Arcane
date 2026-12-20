#! arcsyntax-test grammar="C++" marker="//"
#include <vector>
// <- keyword.control.directive.cpp
//^^^^^^^ keyword.control.directive.cpp
//       ^^^^^^^^ string.quoted.other.include.cpp
namespace Arcane::Text {
// <- keyword.other.cpp
//^^^^^^^ keyword.other.cpp
//        ^^^^^^ storage.type.cpp
//              ^^ keyword.operator.cpp
//                ^^^^ none
template <typename T> class Pool final : public Base {
// <- keyword.other.cpp
//^^^^^^ keyword.other.cpp
//       ^ keyword.operator.cpp
//        ^^^^^^^^ keyword.other.cpp
//                    ^^^^^ keyword.other.cpp
//                          ^^^^ storage.type.cpp
//                                       ^^^^^^ keyword.other.cpp
public:
// <- keyword.other.cpp
//^^^^ keyword.other.cpp
//    ^ keyword.operator.cpp
    static constexpr std::size_t kCount = 0b1010'1010u;
//  ^^^^^^ keyword.other.cpp
//         ^^^^^^^^^ keyword.other.cpp
//                   ^^^ entity.name.type.cpp
//                      ^^ keyword.operator.cpp
//                        ^^^^^^ entity.name.type.cpp
//                                        ^^^^^^^^^^^^ constant.numeric.binary.cpp
    std::vector<T> items;
//  ^^^ entity.name.type.cpp
//       ^^^^^^ none
//                 ^^^^^ none
    virtual bool Add(const T& item) noexcept override;
//  ^^^^^^^ keyword.other.cpp
//          ^^^^ storage.type.cpp
//               ^^^ entity.name.function.cpp
//                   ^^^^^ keyword.other.cpp
//                          ^ keyword.operator.cpp
//                                  ^^^^^^^^ keyword.other.cpp
//                                           ^^^^^^^^ keyword.other.cpp
};
bool Pool::Add(const Item &item) noexcept
// <- storage.type.cpp
//^^ storage.type.cpp
//   ^^^^ entity.name.type.cpp
//       ^^ keyword.operator.cpp
//         ^^^ entity.name.function.cpp
//                   ^^^^ entity.name.type.cpp
//                        ^ keyword.operator.cpp
{
    auto* node = new Node{ nullptr, 42 }; // R"(raw)" in a comment stays one
//  ^^^^ keyword.other.cpp
//               ^^^ keyword.other.cpp
//                   ^^^^ none
//                         ^^^^^^^ keyword.other.cpp
//                                  ^^ constant.numeric.cpp
//                                        ^^^^ comment.line.double-slash.cpp
    if (!node) throw std::bad_alloc();
//  ^^ keyword.control.cpp
//      ^ keyword.operator.cpp
//             ^^^^^ keyword.control.cpp
//                   ^^^ entity.name.type.cpp
//                        ^^^^^^^^^ entity.name.function.cpp
    co_return static_cast<bool>(items.size() > ARC_LIMIT);
//  ^^^^^^^^^ keyword.control.cpp
//            ^^^^^^^^^^^ keyword.other.cpp
//                        ^^^^ storage.type.cpp
//                                    ^^^^ entity.name.function.cpp
//                                             ^^^^^^^^^ constant.other.cpp
}
} // namespace Arcane::Text
//^^^^^^^^^^^^ comment.line.double-slash.cpp
static const std::regex leak(R"rx((/\s*L?"(Saved|Intermediate|Diagnostics)")|(L?"LOCALAPPDATA")|(temp_directory_path\s*\())rx");
//                           ^^^^^ string.quoted.raw.cpp
//                                         ^^^^^ string.quoted.raw.cpp
//                                                                              ^^^^^^^^^^^^^^ string.quoted.raw.cpp
//                                                                                                                        ^^^^ string.quoted.raw.cpp
//                                                                                                                            ^^ none
int afterRegex = 1;
// <- storage.type.cpp
//^ storage.type.cpp
//  ^^^^^^^^^^ none
return *Arcane::InputActionAsset::FromJson(nlohmann::json::parse(R"JSON({
//                                                               ^^^^^^^^ string.quoted.raw.cpp
    "version":1,"id":"11111111-1111-4111-8111-111111111111",
//  ^^^^^^^^^ string.quoted.raw.cpp
//                    ^^^^^^^^ string.quoted.raw.cpp
      {"id":"44444444-4444-4444-8444-444444444444","path":"<Keyboard>/space"}]}
//                                                        ^^^^^^^^^^^^^^^^^^ string.quoted.raw.cpp
})JSON"));
// <- string.quoted.raw.cpp
//^^^^^ string.quoted.raw.cpp
//     ^^^ none
const std::string poisoned = R"ini([Window][ArcaneRuntime]
//                           ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^ string.quoted.raw.cpp
Pos=59,60
// <- string.quoted.raw.cpp
//^^^^^^^ string.quoted.raw.cpp
)ini";
// <- string.quoted.raw.cpp
//^^^ string.quoted.raw.cpp
//   ^ none
constexpr std::string_view kGood = R"({"match":"//.*$","scope":"comment.line.t"})";
//                                 ^^^^ string.quoted.raw.cpp
//                                             ^^^^^^^ string.quoted.raw.cpp
//                                                                             ^^^ string.quoted.raw.cpp
//                                                                                ^ none
const auto wide = LR"(C:\Users\a "b")";
//                ^^^^^^^^^^^^^^^^^^^^ string.quoted.raw.cpp
const std::string label = "Errors (" + count + ")###errors";
//                        ^^^^^^^^^^ string.quoted.double.cpp
//                                     ^^^^^ none
//                                             ^^^^^^^^^^^^ string.quoted.double.cpp
#error don't include this header twice
// <- keyword.control.directive.cpp
//^^^^ keyword.control.directive.cpp
//        ^^^^^^^^^^^^^^^^^^^^^^^^^^^^ string.quoted.single.cpp
bool fine = true;
// <- storage.type.cpp
//^^ storage.type.cpp
//   ^^^^ none
//          ^^^^ constant.language.cpp
const char* msg = "unterminated
//                ^^^^^^^^^^^^^ string.quoted.double.cpp
int afterString = 3;
// <- storage.type.cpp
//^ storage.type.cpp
//                ^ constant.numeric.cpp
