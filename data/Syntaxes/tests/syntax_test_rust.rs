#! arcsyntax-test grammar="Rust" marker="//>"
//! Release manifest signing for the Arcane Hub.
//> <- comment.line.documentation.rust
//>^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^ comment.line.documentation.rust
// a plain comment
//> <- comment.line.double-slash.rust
//>^^^^^^^^^^^^^^^ comment.line.double-slash.rust
#![deny(unsafe_code)]
//> <- meta.attribute.rust
//>^^^^^^^^^^^^^^^^^^ meta.attribute.rust
use std::{collections::HashMap, fmt};
//> <- keyword.other.rust
//> ^^^ none
//>                    ^^^^^^^ entity.name.type.rust
//>                             ^^^ none
/// The signed release record.
//> <- comment.line.documentation.rust
//>^^^^^^^^^^^^^^^^^^^^^^^^^^^ comment.line.documentation.rust
#[derive(Debug, Clone, serde::Deserialize)]
//> <- meta.attribute.rust
//>^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^ meta.attribute.rust
pub struct Release<'a, T: Clone> {
//> <- storage.modifier.rust
//> ^^^^^^ storage.type.rust
//>        ^^^^^^^ entity.name.type.rust
//>               ^ keyword.operator.rust
//>                ^^ storage.modifier.lifetime.rust
//>                    ^ entity.name.type.rust
//>                       ^^^^^ entity.name.type.rust
    pub name: &'a str,
//> ^^^ storage.modifier.rust
//>     ^^^^ none
//>           ^ keyword.operator.rust
//>            ^^ storage.modifier.lifetime.rust
//>               ^^^ support.type.primitive.rust
    size: u64, ratio: f32, assets: Vec<T>, ok: bool,
//>       ^^^ support.type.primitive.rust
//>                   ^^^ support.type.primitive.rust
//>                                ^^^ entity.name.type.rust
//>                                    ^ entity.name.type.rust
//>                                            ^^^^ support.type.primitive.rust
}
const MAX_RETRIES: usize = 3;
//> <- storage.type.rust
//>^^ storage.type.rust
//>   ^^^^^^^^^^^ constant.other.rust
//>                ^^^^^ support.type.primitive.rust
//>                        ^ constant.numeric.rust
/* outer /* nested */ still a comment */ static mut COUNT: i32 = -1;
//> <- comment.block.rust
//>^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^ comment.block.rust
//>                                      ^^^^^^ storage.type.rust
//>                                             ^^^ storage.modifier.rust
//>                                                 ^^^^^ constant.other.rust
//>                                                        ^^^ support.type.primitive.rust
//>                                                              ^ keyword.operator.rust
//>                                                               ^ constant.numeric.rust
/** Doc block
//> <- comment.block.documentation.rust
//>^^^^^^^^^^ comment.block.documentation.rust
    spanning lines */
//> <- comment.block.documentation.rust
//>^^^^^^^^^^^^^^^^^^ comment.block.documentation.rust
impl<'a, T: Clone> fmt::Display for Release<'a, T> where T: Send {
//> <- keyword.other.rust
//>^ keyword.other.rust
//>  ^^ storage.modifier.lifetime.rust
//>                ^^^ none
//>                     ^^^^^^^ entity.name.type.rust
//>                             ^^^ keyword.control.rust
//>                                 ^^^^^^^ entity.name.type.rust
//>                                                ^^^^^ keyword.other.rust
//>                                                         ^^^^ entity.name.type.rust
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
//> ^^ storage.type.rust
//>    ^^^ entity.name.function.rust
//>         ^^^^ variable.language.rust
//>                   ^^^ storage.modifier.rust
//>                            ^^^^^^^^^ entity.name.type.rust
//>                                      ^^ storage.modifier.lifetime.rust
//>                                           ^^ keyword.operator.rust
//>                                                   ^^^^^^ entity.name.type.rust
        let raw = r#"{"name": "a \n"}"#; let plain = r"C:\path"; let b = b"bytes\x00";
//>     ^^^ storage.type.rust
//>         ^^^ none
//>               ^^^^^^^^^^^^^^^^^^^^^ string.quoted.other.raw.rust
//>                                      ^^^ storage.type.rust
//>                                                  ^^^^^^^^^^ string.quoted.other.raw.rust
//>                                                                      ^^^^^^^ string.quoted.double.rust
//>                                                                             ^^^^ constant.character.escape.rust
//>                                                                                 ^ string.quoted.double.rust
        let c = 'x'; let nl = '\n'; let u = '\u{1F600}'; let byte = b'A';
//>             ^^^ string.quoted.single.rust
//>                           ^^^^ string.quoted.single.rust
//>                                         ^^^^^^^^^^^ string.quoted.single.rust
//>                                                                 ^^^^ string.quoted.single.rust
        'outer: loop { if self.size > 0x_FF_u64 || 1_000usize == 0o17 { break 'outer; } }
//>     ^^^^^^ storage.modifier.lifetime.rust
//>             ^^^^ keyword.control.rust
//>                    ^^ keyword.control.rust
//>                       ^^^^ variable.language.rust
//>                                 ^ keyword.operator.rust
//>                                   ^^^^^^^^^ constant.numeric.rust
//>                                             ^^ keyword.operator.rust
//>                                                ^^^^^^^^^^ constant.numeric.rust
//>                                                           ^^ keyword.operator.rust
//>                                                              ^^^^ constant.numeric.rust
//>                                                                     ^^^^^ keyword.control.rust
//>                                                                           ^^^^^^ storage.modifier.lifetime.rust
        let x = 2.5e-3f64 + 1.0 + (0..10).len() as f64 + 0b1010 as f64;
//>             ^^^^^^^^^ constant.numeric.rust
//>                         ^^^ constant.numeric.rust
//>                                ^ constant.numeric.rust
//>                                 ^^ none
//>                                   ^^ constant.numeric.rust
//>                                       ^^^ entity.name.function.rust
//>                                             ^^ keyword.other.rust
//>                                                ^^^ support.type.primitive.rust
//>                                                      ^^^^^^ constant.numeric.rust
        match self.assets.first() { Some(a) => write!(f, "{}: {a}", self.name), None => Ok(()) }
//>     ^^^^^ keyword.control.rust
//>                       ^^^^^ entity.name.function.rust
//>                                 ^^^^ entity.name.type.rust
//>                                         ^^ keyword.operator.rust
//>                                            ^^^^^^ entity.name.function.macro.rust
//>                                                      ^^^^^^^^^ string.quoted.double.rust
//>                                                                             ^^^^ entity.name.type.rust
//>                                                                                     ^^ entity.name.type.rust
    }
}
pub(crate) async fn load<T>(r#type: &str) -> Result<Self, Box<dyn std::error::Error>> {
//> <- storage.modifier.rust
//> ^^^^^ variable.language.rust
//>        ^^^^^ storage.modifier.rust
//>              ^^ storage.type.rust
//>                 ^^^^ entity.name.function.rust
//>                      ^ entity.name.type.rust
//>                         ^^^^^^ none
//>                                  ^^^ support.type.primitive.rust
//>                                                 ^^^^ variable.language.rust
//>                                                       ^^^ entity.name.type.rust
//>                                                           ^^^ storage.modifier.rust
//>                                                                           ^^^^^ entity.name.type.rust
    let s = "multi
//>         ^^^^^^ string.quoted.double.rust
line string \" still";
//> <- string.quoted.double.rust
//>^^^^^^^^^ string.quoted.double.rust
//>         ^^ constant.character.escape.rust
//>           ^^^^^^^ string.quoted.double.rust
    vec![1, 2].iter().map(|v| v * 2).collect::<Vec<_>>().is_empty().then(|| true).ok_or(false)?;
//> ^^^^ entity.name.function.macro.rust
//>            ^^^^ entity.name.function.rust
//>                   ^^^ entity.name.function.rust
//>                       ^ keyword.operator.rust
//>                                  ^^^^^^^ entity.name.function.rust
//>                                            ^^^ entity.name.type.rust
//>                                                                         ^^^^ constant.language.rust
//>                                                                                     ^^^^^ constant.language.rust
//>                                                                                           ^ keyword.operator.rust
    unsafe { return Err(Box::new(MyError::from(x != 0))); }
//> ^^^^^^ storage.modifier.rust
//>          ^^^^^^ keyword.control.rust
//>                 ^^^ entity.name.type.rust
//>                          ^^^ entity.name.function.rust
//>                              ^^^^^^^ entity.name.type.rust
//>                                       ^^^^ entity.name.function.rust
//>                                              ^^ keyword.operator.rust
}
enum Kind { A, B(u8) } trait Sign: Send {} type Id = u32; mod tests;
//> <- storage.type.rust
//>^ storage.type.rust
//>  ^^^^ entity.name.type.rust
//>         ^ entity.name.type.rust
//>              ^^ support.type.primitive.rust
//>                    ^^^^^ storage.type.rust
//>                          ^^^^ entity.name.type.rust
//>                                        ^^^^ storage.type.rust
//>                                             ^^ entity.name.type.rust
//>                                                       ^^^ keyword.other.rust
