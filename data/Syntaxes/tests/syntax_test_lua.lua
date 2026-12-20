#! arcsyntax-test grammar="Lua" marker="--"
  -- premake-style script
--^^ comment.line.double-dash.lua
local outputdir = "%{cfg.buildcfg}\n"
-- <- storage.type.lua
--    ^^^^^^^^^ none
--              ^ keyword.operator.lua
--                ^^^^^^^^^^^^^^^^ string.quoted.double.lua
--                                ^^ constant.character.escape.lua
--                                  ^ string.quoted.double.lua
function M.build(self, opts)
-- <- storage.type.lua
--         ^^^^^ entity.name.function.lua
--               ^^^^ variable.language.self.lua
  if opts.n >= 0x1F and not opts.skip then
--^^ keyword.control.lua
--          ^^ keyword.operator.lua
--             ^^^^ constant.numeric.hex.lua
--                  ^^^ keyword.operator.logical.lua
--                                    ^^^^ keyword.control.lua
    print('done', 3.5e2, nil) --[[ inline
--  ^^^^^ entity.name.function.lua
--        ^^^^^^ string.quoted.single.lua
--                ^^^^^ constant.numeric.lua
--                       ^^^ constant.language.lua
--                            ^^^^^^^^^^^ comment.block.lua
    block comment ]] local x <const> = [[long
-- <- comment.block.lua
--                ^^ comment.block.lua
--                   ^^^^^ storage.type.lua
--                           ^^^^^^^ storage.modifier.attribute.lua
--                                     ^^^^^^ string.quoted.other.multiline.lua
string]] goto ::done::
-- <- string.quoted.other.multiline.lua
--       ^^^^ keyword.control.lua
--            ^^^^^^^^ entity.name.label.lua
  end
--^^^ keyword.control.lua
  return t[1] .. "x"
--^^^^^^ keyword.control.lua
--            ^^ keyword.operator.lua
end
-- <- keyword.control.lua
