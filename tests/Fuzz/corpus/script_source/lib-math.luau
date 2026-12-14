local total = 0
for i = 1, 50 do
    total += math.random(1, 6) + math.noise(i / 7) + math.floor(math.sqrt(i)) + math.clamp(i, 1, 10) + math.sign(-i) + math.round(i / 3)
end
local v = vector.create(1, 2, 3)
print(total, math.fmod(1, 0), 0 / 0, 1 / 0, math.map(1, 0, 2, 0, 10), math.lerp(0, 1, 0.5), vector.normalize(v), vector.cross(v, v), vector.dot(v, v), vector.magnitude(v))
print(bit32.band(1e300, 3), bit32.lshift(1, 40), bit32.extract(0xff, 4, 4), bit32.countlz(1), bit32.byteswap(1))
return {}
