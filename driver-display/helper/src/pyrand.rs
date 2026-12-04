//! Python's random module, as far as the build uses it: random.Random(seed) for an int seed (MT19937 seeded with
//! init_by_array over the seed's 32-bit words), getrandbits(k) (32-bit words, the first the least significant), and
//! uuid.UUID(int=..., version=4) as text. The build's widget ids and node guids come from it, so they match Python's.

pub struct PyRandom {
    mt: [u32; 624],
    idx: usize,
}

impl PyRandom {
    pub fn new(seed: u64) -> PyRandom {
        // the seed's 32-bit words, least significant first (at least one)
        let mut key = Vec::new();
        let mut s = seed;
        loop {
            key.push(s as u32);
            s >>= 32;
            if s == 0 {
                break;
            }
        }
        let mut r = PyRandom { mt: [0; 624], idx: 624 };
        r.init_genrand(19650218);
        let (n, klen) = (624usize, key.len());
        let (mut i, mut j) = (1usize, 0usize);
        let mut k = n.max(klen);
        while k > 0 {
            let prev = r.mt[i - 1];
            r.mt[i] = (r.mt[i] ^ (prev ^ (prev >> 30)).wrapping_mul(1664525)).wrapping_add(key[j]).wrapping_add(j as u32);
            i += 1;
            j += 1;
            if i >= n {
                r.mt[0] = r.mt[n - 1];
                i = 1;
            }
            if j >= klen {
                j = 0;
            }
            k -= 1;
        }
        k = n - 1;
        while k > 0 {
            let prev = r.mt[i - 1];
            r.mt[i] = (r.mt[i] ^ (prev ^ (prev >> 30)).wrapping_mul(1566083941)).wrapping_sub(i as u32);
            i += 1;
            if i >= n {
                r.mt[0] = r.mt[n - 1];
                i = 1;
            }
            k -= 1;
        }
        r.mt[0] = 0x80000000;
        r.idx = 624;
        r
    }

    fn init_genrand(&mut self, s: u32) {
        self.mt[0] = s;
        for i in 1..624 {
            let p = self.mt[i - 1];
            self.mt[i] = 1812433253u32.wrapping_mul(p ^ (p >> 30)).wrapping_add(i as u32);
        }
        self.idx = 624;
    }

    fn genrand(&mut self) -> u32 {
        const UPPER: u32 = 0x80000000;
        const LOWER: u32 = 0x7fffffff;
        const MAG: [u32; 2] = [0, 0x9908b0df];
        if self.idx >= 624 {
            for kk in 0..624 {
                let y = (self.mt[kk] & UPPER) | (self.mt[(kk + 1) % 624] & LOWER);
                self.mt[kk] = self.mt[(kk + 397) % 624] ^ (y >> 1) ^ MAG[(y & 1) as usize];
            }
            self.idx = 0;
        }
        let mut y = self.mt[self.idx];
        self.idx += 1;
        y ^= y >> 11;
        y ^= (y << 7) & 0x9d2c5680;
        y ^= (y << 15) & 0xefc60000;
        y ^= y >> 18;
        y
    }

    pub fn getrandbits32(&mut self) -> u32 {
        self.genrand()
    }

    pub fn getrandbits128(&mut self) -> u128 {
        let mut v: u128 = 0;
        for i in 0..4 {
            v |= (self.genrand() as u128) << (32 * i);
        }
        v
    }

    /// str(uuid.UUID(int=getrandbits(128), version=4))
    pub fn uuid4(&mut self) -> String {
        let mut n = self.getrandbits128();
        n &= !(0xc000u128 << 48);
        n |= 0x8000u128 << 48;
        n &= !(0xf000u128 << 64);
        n |= 4u128 << 76;
        let h = format!("{n:032x}");
        format!("{}-{}-{}-{}-{}", &h[0..8], &h[8..12], &h[12..16], &h[16..20], &h[20..32])
    }
}

pub fn djb2(s: &str) -> u32 {
    let mut h: u32 = 5381;
    for c in s.bytes() {
        h = h.wrapping_mul(33).wrapping_add(c as u32);
    }
    h
}
