local data = buffer.create(64)
buffer.writeu8(data, 0, 1)
buffer.writei32(data, 4, -1)
buffer.writef64(data, 8, 1 / 0)
buffer.writestring(data, 16, "text")
buffer.copy(data, 32, data, 0, 8)
buffer.fill(data, 40, 7, 8)
buffer.writebits(data, 3, 12, 0xabc)
print(buffer.readu8(data, 0), buffer.readi32(data, 4), buffer.readf64(data, 8), buffer.readstring(data, 16, 4), buffer.readbits(data, 3, 12), buffer.len(data))
print(#buffer.tostring(buffer.fromstring("abc")), pcall(buffer.readu32, data, 62))
for _, code in utf8.codes("héllo") do
    print(utf8.char(code), utf8.len("héllo"), utf8.offset("héllo", 3), utf8.codepoint("héllo", 1, -1), utf8.charpattern)
end
return {}
