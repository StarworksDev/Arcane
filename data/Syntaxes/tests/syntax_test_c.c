#! arcsyntax-test grammar="C" marker="//"
#include <stdio.h>
// <- keyword.control.directive.c
//^^^^^^^ keyword.control.directive.c
//       ^^^^^^^^^ string.quoted.other.include.c
#include "local.h"
// <- keyword.control.directive.c
//^^^^^^ keyword.control.directive.c
//       ^^^^^^^^^ string.quoted.double.c
#define MAX_ITEMS 64
// <- keyword.control.directive.c
//^^^^^ keyword.control.directive.c
//      ^^^^^^^^^ none
//                ^^ constant.numeric.c
#pragma region Parsing
// <- keyword.control.directive.c
//^^^^^ keyword.control.directive.c
typedef struct Node Node;
// <- keyword.other.c
//^^^^^ keyword.other.c
//      ^^^^^^ keyword.other.c
//             ^^^^ storage.type.c
static const char* kName = "tab\there";
// <- keyword.other.c
//^^^^ keyword.other.c
//     ^^^^^ keyword.other.c
//           ^^^^ storage.type.c
//               ^ keyword.operator.c
//                 ^^^^^ none
//                         ^^^^ string.quoted.double.c
//                             ^^ string.quoted.double.c
//                       ^ keyword.operator.c
static Node* head = NULL;
// <- keyword.other.c
//^^^^ keyword.other.c
//     ^^^^ entity.name.type.c
//                  ^^^^ constant.language.c
unsigned long total = 0x1Fu + 017 + 1.5e3f + .25;
// <- storage.type.c
//^^^^^^ storage.type.c
//       ^^^^ storage.type.c
//                    ^^^^^ constant.numeric.hex.c
//                            ^ keyword.other.octal-prefix.c
//                             ^^ constant.numeric.octal.c
//                                  ^^^^^^ constant.numeric.c
//                                           ^^^ constant.numeric.c
int main(int argc, char** argv) /* entry
// <- storage.type.c
//^ storage.type.c
//  ^^^^ entity.name.function.c
//           ^^^^ none
//                              ^^^^^^^^ comment.block.c
   still comment */ {
// ^^^^^ comment.block.c
//               ^^ comment.block.c
//                  ^ none
    Node *next = head;
//  ^^^^ entity.name.type.c
//       ^ keyword.operator.c
    Item copy;
//  ^^^^ entity.name.type.c
//       ^^^^ none
    Item* make(void);
//  ^^^^ entity.name.type.c
//      ^ keyword.operator.c
//        ^^^^ entity.name.function.c
//             ^^^^ storage.type.c
    if (argc > 1 && argv[1][0] == '-') return __LINE__;
//  ^^ keyword.control.c
//           ^ keyword.operator.c
//               ^^ keyword.operator.c
//                                ^^^ string.quoted.single.c
//                                     ^^^^^^ keyword.control.c
//                                            ^^^^^^^^ constant.other.c
    printf("%d\n", MAX_ITEMS); // done
//  ^^^^^^ entity.name.function.c
//         ^^^ string.quoted.double.c
//                 ^^^^^^^^^ constant.other.c
//                             ^^^^^^^ comment.line.double-slash.c
    while (true) break;
//  ^^^^^ keyword.control.c
//         ^^^^ constant.language.c
//               ^^^^^ keyword.control.c
}
#pragma endregion
// <- keyword.control.directive.c
//^^^^^ keyword.control.directive.c
#error don't build this file directly
// <- keyword.control.directive.c
//^^^^ keyword.control.directive.c
//        ^^^^^^^^^^^^^^^^^^^^^^^^^^^ string.quoted.single.c
int afterError = 1;
// <- storage.type.c
//^ storage.type.c
//  ^^^^^^^^^^ none
//             ^ keyword.operator.c
//               ^ constant.numeric.c
static const char kQuote = '"';
//                         ^^^ string.quoted.single.c
//                            ^ none
if (c == '"' || c == '\\') return;
//       ^^^ string.quoted.single.c
//                   ^^^^ string.quoted.single.c
//                         ^^^^^^ keyword.control.c
puts("tab\tthen \"quoted\" end");
// <- entity.name.function.c
//^^ entity.name.function.c
//   ^^^^^^^^^^^^^^^^^^^^^^^^^^ string.quoted.double.c
//                             ^^ none
char* open = "no closing quote
//           ^^^^^^^^^^^^^^^^^ string.quoted.double.c
int next = 2;
// <- storage.type.c
//^ storage.type.c
//  ^^^^ none
//         ^ constant.numeric.c
