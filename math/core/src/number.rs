// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//! Decimal number: integer times power of ten, 60 significant digits, tracks exactness

use crate::most::Failure;
use num_bigint::{BigInt, Sign};
use num_integer::Integer;
use num_traits::{One, Signed, Zero};

pub const DIGIT_PLACES: i64 = 60;
pub const MAX_EXPONENT: i64 = 999_999_999;

#[derive(Clone, Debug, PartialEq)]
pub struct Number {
    m: BigInt,
    e: i64,
    is_exact: bool,
}

pub fn ten(n: i64) -> BigInt {
    BigInt::from(10).pow(u32::try_from(n.max(0)).unwrap_or(0))
}

pub fn divide(a: &BigInt, b: &BigInt) -> BigInt {
    let (q, r) = a.div_rem(b);
    if r.abs() * 2 >= *b { q + a.signum() } else { q }
}

impl Number {
    pub fn newer(m: BigInt, e: i64, is_exact: bool) -> Self {
        if m.is_zero() {
            return Number { m, e: 0, is_exact };
        }
        let c = Number { m, e, is_exact };
        if c.digits().len() as i64 > DIGIT_PLACES { Number { is_exact: false, ..c.round(DIGIT_PLACES) } } else { c.align() }
    }

    fn align(self) -> Self {
        let s = self.digits();
        let nul = (s.len() - s.trim_end_matches('0').len()) as i64;
        if nul == 0 || self.m.is_zero() { self } else { Number { m: self.m / ten(nul), e: self.e + nul, is_exact: self.is_exact } }
    }

    pub fn whole(n: i64) -> Self {
        Self::newer(n.into(), 0, true)
    }

    /// Digits, decimal point and optionally E with exponent only
    pub fn from_text(t: &str) -> Result<Self, Failure> {
        let (base, moc) = t.split_once('E').unwrap_or((t, "0"));
        let (whole_word, fraction) = base.split_once('.').unwrap_or((base, ""));
        let m = BigInt::parse_bytes(format!("0{whole_word}{fraction}").as_bytes(), 10).ok_or(Failure::MissingNumber)?;
        if m.is_zero() {
            return Ok(Self::whole(0));
        }
        let e: i64 = moc.parse().map_err(|_| if moc.starts_with('-') { Failure::TooSmall } else { Failure::TooLarge })?;
        if e.abs() > 2 * MAX_EXPONENT {
            return Err(if e < 0 { Failure::TooSmall } else { Failure::TooLarge });
        }
        Self::newer(m, e - fraction.len() as i64, true).check_now()
    }

    pub fn check_now(self) -> Result<Self, Failure> {
        match self.rad() {
            r if r > MAX_EXPONENT + 1 => Err(Failure::TooLarge),
            r if r < -MAX_EXPONENT => Err(Failure::TooSmall),
            _ => Ok(self),
        }
    }

    pub fn to_save(&self) -> String {
        format!("{}E{}{}", self.m, self.e, if self.is_exact { "" } else { "~" })
    }
    pub fn from_save(t: &str) -> Option<Self> {
        let (t, is_exact) = t.strip_suffix('~').map_or((t, true), |t| (t, false));
        let (m, e) = t.split_once('E')?;
        if m.len() > 2 * DIGIT_PLACES as usize {
            return None;
        }
        let e: i64 = e.parse().ok()?;
        if e.abs() > 2 * MAX_EXPONENT {
            return None;
        }
        Self::newer(m.parse().ok()?, e, is_exact).check_now().ok()
    }

    pub fn digits(&self) -> String {
        self.m.magnitude().to_string()
    }
    pub fn exponent(&self) -> i64 {
        self.e
    }
    pub fn rad(&self) -> i64 {
        if self.zero() { 0 } else { self.digits().len() as i64 + self.e }
    }
    pub fn zero(&self) -> bool {
        self.m.is_zero()
    }
    pub fn negative(&self) -> bool {
        self.m.sign() == Sign::Minus
    }
    pub fn is_exact(&self) -> bool {
        self.is_exact
    }
    pub fn inexact(mut self) -> Self {
        self.is_exact = false;
        self
    }

    pub fn round(&self, digit_places: i64) -> Self {
        let extra = self.digits().len() as i64 - digit_places;
        if extra <= 0 {
            return self.clone();
        }
        Number { m: divide(&self.m, &ten(extra)), e: self.e + extra, is_exact: self.is_exact }.align()
    }
    /// Inexact number without the last uncertain places: 0.999…9 is 1
    pub fn cleaned(&self) -> Self {
        if self.is_exact { self.clone() } else { self.round(45) }
    }

    pub fn opposite(&self) -> Self {
        Number { m: -&self.m, ..self.clone() }
    }
    pub fn absolute(&self) -> Self {
        Number { m: self.m.abs(), ..self.clone() }
    }

    pub fn plus(&self, b: &Self) -> Self {
        let is_exact = self.is_exact && b.is_exact;
        if self.zero() || b.zero() {
            return Number { is_exact, ..if self.zero() { b.clone() } else { self.clone() } };
        }
        let (too_large, male) = if self.rad() >= b.rad() { (self, b) } else { (b, self) };
        if too_large.rad() - male.rad() > DIGIT_PLACES + 5 {
            return too_large.clone().inexact();
        }
        let e = self.e.min(b.e);
        let c = Self::newer(&self.m * ten(self.e - e) + &b.m * ten(b.e - e), e, is_exact);
        // Difference of nearly equal inexact numbers is only noise
        if !c.is_exact && !c.zero() && c.rad() < too_large.rad() - 50 { Self::whole(0).inexact() } else { c }
    }
    pub fn minus(&self, b: &Self) -> Self {
        self.plus(&b.opposite())
    }
    pub fn times(&self, b: &Self) -> Self {
        Self::newer(&self.m * &b.m, self.e + b.e, self.is_exact && b.is_exact)
    }
    pub fn divided_by(&self, b: &Self) -> Result<Self, Failure> {
        if b.zero() {
            return Err(Failure::DivisionByZero);
        }
        let k = DIGIT_PLACES + 5 + b.digits().len() as i64;
        let (q, r) = (&self.m * ten(k)).div_rem(&b.m);
        Ok(Self::newer(q, self.e - b.e - k, self.is_exact && b.is_exact && r.is_zero()))
    }

    /// Remainder with the sign of the divisor
    pub fn remainder(&self, b: &Self) -> Result<Self, Failure> {
        if b.zero() {
            return Err(Failure::DivisionByZero);
        }
        let (a, b, is_exact) = (self.cleaned(), b.cleaned(), self.is_exact && b.is_exact);
        if a.rad() - b.rad() > 50 {
            return Err(Failure::TooLarge);
        }
        if b.rad() - a.rad() > 50 {
            return Ok(if a.zero() || a.negative() == b.negative() { a } else { a.plus(&b) });
        }
        let e = a.e.min(b.e);
        Ok(Self::newer((a.m * ten(a.e - e)).mod_floor(&(b.m * ten(b.e - e))), e, is_exact))
    }

    pub fn root(&self, n: u32) -> Result<Self, Failure> {
        if self.negative() && n % 2 == 0 {
            return Err(Failure::RootOfNegative);
        }
        if self.zero() {
            return Ok(self.clone());
        }
        let divide_by = i64::from(n);
        let mut k = divide_by * (DIGIT_PLACES + 5);
        k += (self.e - k).rem_euclid(divide_by);
        let m = &self.m * ten(k);
        let o = m.nth_root(n);
        let is_exact = self.is_exact && o.pow(n) == m;
        Ok(Self::newer(o, (self.e - k) / divide_by, is_exact))
    }

    pub fn is_whole(&self) -> bool {
        self.e >= 0
    }
    pub fn even_zeros(&self) -> bool {
        self.e > 0 || self.m.is_even()
    }
    pub fn small_whole(&self) -> Option<u64> {
        if self.e < 0 || self.rad() > 18 { None } else { u64::try_from(&self.m * ten(self.e)).ok() }
    }
    pub fn as_f64(&self) -> f64 {
        let c = self.round(18);
        format!("{}e{}", c.m, c.e).parse().unwrap_or(0.0)
    }
    pub fn estimate_order(&self) -> f64 {
        let c = self.absolute().round(18);
        c.m.to_string().parse::<f64>().unwrap_or(1.0).log10() + c.e as f64
    }

    /// Fixed point with the given places; caller ensures a sane order
    pub fn fixed(&self, digit_places: i64) -> BigInt {
        let p = self.e + digit_places;
        if p >= 0 {
            &self.m * ten(p)
        } else if p < -2 * DIGIT_PLACES - 10 {
            BigInt::zero()
        } else {
            divide(&self.m, &ten(-p))
        }
    }

    pub fn factorial(&self) -> Result<Self, Failure> {
        let c = self.cleaned();
        let n = c.small_whole().filter(|n| *n <= 5000).ok_or(Failure::Factorial)?;
        let (mut v, mut band) = (Number { m: BigInt::one(), e: 0, is_exact: self.is_exact }, 1u64);
        for i in 2..=n {
            band *= i;
            if band > 1 << 50 || i == n {
                v = v.times(&Self::newer(band.into(), 0, true));
                band = 1;
            }
        }
        Ok(v)
    }
}
