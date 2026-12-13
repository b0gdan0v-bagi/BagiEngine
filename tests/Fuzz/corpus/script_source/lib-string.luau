local text = string.rep("one two three ", 20)
local words = 0
for word in string.gmatch(text, "%a+") do
    words += 1
end
print(words, string.find(text, "two", 1, true), string.match(text, "(%a+)%s(%a+)"), string.gsub(text, "(o)", "%1%1"), #string.split(text, " "))
print(string.format("%d %s %q %08.3f %*", 1, "s", "a\n", 2.5, {}), string.byte("abc", 1, -1), string.char(97, 98), string.upper(text), string.lower(text), string.reverse(text))
print(string.len(text), string.sub(text, -5), string.unpack("i4d", string.pack("i4d", 1, 2.5)), string.packsize("i4"), `interpolated {words}`)
return {}
