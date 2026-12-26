// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//! Functions on decimal numbers: 120-digit fixed point inside, 60 significant digits out

use crate::number::{ten, divide, Number, MAX_EXPONENT};
use crate::most::Failure;
use num_bigint::BigInt;
use num_integer::Integer;
use num_traits::{One, Signed, ToPrimitive, Zero};
use std::sync::OnceLock;

const S: i64 = 120;
type V = Result<Number, Failure>;

struct Stale {
    single: BigInt,
    pi: BigInt,
    ln10: BigInt,
}

fn stale() -> &'static Stale {
    static M: OnceLock<Stale> = OnceLock::new();
    M.get_or_init(|| {
        // Series for arctg(1/n), with alternate = false artgh(1/n)
        let series = |n: i64, alternate: bool| {
            let (mut clen, mut sum, mut k) = (ten(S + 5) / n, BigInt::zero(), 1i64);
            while !clen.is_zero() {
                if alternate && k % 4 == 3 { sum -= &clen / k } else { sum += &clen / k }
                clen /= n * n;
                k += 2;
            }
            sum
        };
        let back = |c: BigInt| divide(&c, &ten(5));
        // Machin: π = 16 arctg 1/5 − 4 arctg 1/239; ln 10 = 6 artgh 1/3 + 2 artgh 1/9
        Stale { single: ten(S), pi: back(series(5, true) * 16 - series(239, true) * 4), ln10: back(series(3, false) * 6 + series(9, false) * 2) }
    })
}

fn ven(v: BigInt) -> Number {
    Number::newer(v, -S, false)
}
fn times(a: &BigInt, b: &BigInt) -> BigInt {
    a * b / &stale().single
}

pub fn pi() -> Number {
    ven(stale().pi.clone())
}
pub fn e() -> Number {
    ven(exp_fixed(&stale().single))
}

fn exp_fixed(x: &BigInt) -> BigInt {
    let single = &stale().single;
    let x: BigInt = x >> 16;
    let (mut clen, mut sum, mut k) = (single.clone(), BigInt::zero(), 1);
    while !clen.is_zero() {
        sum += &clen;
        clen = times(&clen, &x) / k;
        k += 1;
    }
    (0..16).fold(sum, |s, _| times(&s, &s))
}

pub fn exp(x: &Number) -> V {
    if x.zero() {
        return Ok(Number::whole(1));
    }
    if x.rad() > 11 {
        return Err(if x.negative() { Failure::TooSmall } else { Failure::TooLarge });
    }
    let (f, ln10) = (x.fixed(S), &stale().ln10);
    let k = divide(&f, ln10);
    let offset = Number::newer(BigInt::one(), k.to_i64().ok_or(Failure::TooLarge)?, true);
    ven(exp_fixed(&(f - k * ln10))).times(&offset).check_now()
}

fn ln_fixed(x: &Number) -> Result<BigInt, Failure> {
    if x.zero() || x.negative() {
        return Err(Failure::Logarithm);
    }
    let k = x.rad() - 1;
    let y = x.times(&Number::newer(BigInt::one(), -k, true)).fixed(S);
    let estimating = (y.to_f64().unwrap_or(1.0) / 1e120).ln();
    let mut z = BigInt::from((estimating * 1e15) as i64) * ten(S - 15);
    for _ in 0..3 {
        let ez = exp_fixed(&z);
        z += (&y - &ez) * 2 * &stale().single / (&y + &ez);
    }
    Ok(z + &stale().ln10 * k)
}

pub fn ln(x: &Number) -> V {
    if *x == Number::whole(1) { Ok(Number::whole(0)) } else { sum(ln_fixed(x)?, x) }
}
pub fn log(x: &Number) -> V {
    // A power of ten has an exact logarithm
    if x.is_exact() && !x.negative() && x.digits() == "1" {
        return Ok(Number::whole(x.exponent()));
    }
    let v = ln_fixed(x)?;
    sum(v * &stale().single / &stale().ln10, x)
}
fn sum(v: BigInt, x: &Number) -> V {
    Ok(if !x.is_exact() && v.abs() < ten(S - 50) { Number::whole(0).inexact() } else { ven(v) })
}

/// Quadrant 0 to 3 and remainder in radians from −π/4 to π/4
fn angle(x: &Number, degree: bool) -> Result<(u8, BigInt), Failure> {
    if x.rad() > 30 {
        return Err(Failure::LargeAngle);
    }
    let s = stale();
    let quarter_turns = if degree { &s.single * 90 } else { &s.pi / 2 };
    let f = x.fixed(S);
    let k = divide(&f, &quarter_turns);
    let mut r = f - &k * quarter_turns;
    if !x.is_exact() && r.abs() < ten(S - 48) * k.abs().max(BigInt::one()) {
        r = BigInt::zero();
    }
    if degree {
        r = r * &s.pi / (&s.single * 180);
    }
    Ok((k.mod_floor(&BigInt::from(4)).to_u8().unwrap_or(0), r))
}

/// Taylor series: od = 1 sine, od = 0 cosine
fn wave(r: &BigInt, od: u32) -> BigInt {
    let r2 = times(r, r);
    let (mut clen, mut sum, mut k) = (if od == 1 { r.clone() } else { stale().single.clone() }, BigInt::zero(), od);
    while !clen.is_zero() {
        sum += &clen;
        clen = -times(&clen, &r2) / ((k + 1) * (k + 2));
        k += 2;
    }
    sum
}

/// For tiny numbers sine, tangent and their inverses equal the argument
fn negligible(x: &Number) -> bool {
    x.rad() < -40
}
fn to_radians(x: &Number, degree: bool) -> V {
    if degree { x.times(&pi()).divided_by(&Number::whole(180)) } else { Ok(x.clone().inexact()) }
}
fn from_radians(v: BigInt, degree: bool) -> V {
    if v.abs() < ten(S - 90) {
        return Ok(Number::whole(0));
    }
    Ok(ven(if degree { v * 180 * &stale().single / &stale().pi } else { v }))
}

fn sin_cos(x: &Number, degree: bool) -> Result<(BigInt, BigInt), Failure> {
    let (k, r) = angle(x, degree)?;
    let (s, c) = (wave(&r, 1), wave(&r, 0));
    Ok(match k {
        0 => (s, c),
        1 => (c, -s),
        2 => (-s, -c),
        _ => (-c, s),
    })
}

pub fn sin(x: &Number, degree: bool) -> V {
    if x.zero() { Ok(x.clone()) } else if negligible(x) { to_radians(x, degree) } else { Ok(ven(sin_cos(x, degree)?.0)) }
}
pub fn cos(x: &Number, degree: bool) -> V {
    Ok(ven(sin_cos(x, degree)?.1))
}
pub fn tan(x: &Number, degree: bool) -> V {
    if x.zero() || negligible(x) {
        return sin(x, degree);
    }
    let (s, c) = sin_cos(x, degree)?;
    if c.is_zero() { Err(Failure::Tangent) } else { ven(s).divided_by(&ven(c)) }
}

fn atan_fixed(t: &BigInt) -> BigInt {
    let s = stale();
    if t.is_negative() {
        return -atan_fixed(&-t);
    }
    if *t > s.single {
        return &s.pi / 2 - atan_fixed(&(&s.single * &s.single / t));
    }
    let square = &s.single * &s.single;
    let t = (0..6).fold(t.clone(), |t, _| &t * &s.single / (&s.single + (&square + &t * &t).sqrt()));
    let t2 = times(&t, &t);
    let (mut clen, mut sum, mut k) = (t, BigInt::zero(), 1i64);
    while !clen.is_zero() {
        sum += &clen / k;
        clen = -times(&clen, &t2);
        k += 2;
    }
    sum * 64
}

pub fn atan(x: &Number, degree: bool) -> V {
    if x.zero() || negligible(x) {
        return negligible_inverse(x, degree);
    }
    if x.rad() > 110 {
        let v = from_radians(&stale().pi / 2, degree)?;
        return Ok(if x.negative() { v.opposite() } else { v });
    }
    from_radians(atan_fixed(&x.fixed(S)), degree)
}
fn negligible_inverse(x: &Number, degree: bool) -> V {
    if degree { x.times(&Number::whole(180)).divided_by(&pi()) } else { Ok(x.clone()) }
}
fn asin_fixed(x: &Number) -> Result<BigInt, Failure> {
    let (s, x) = (stale(), x.cleaned());
    if x.rad() > 1 || x.fixed(S).abs() > s.single {
        return Err(Failure::Arc);
    }
    let f = x.fixed(S);
    let cathetus = (&s.single * &s.single - &f * &f).sqrt();
    Ok(if cathetus.is_zero() { &s.pi / 2 * f.signum() } else { atan_fixed(&(f * &s.single / cathetus)) })
}
pub fn asin(x: &Number, degree: bool) -> V {
    if x.zero() || negligible(x) { negligible_inverse(x, degree) } else { from_radians(asin_fixed(x)?, degree) }
}
pub fn acos(x: &Number, degree: bool) -> V {
    from_radians(&stale().pi / 2 - asin_fixed(x)?, degree)
}

pub fn power(a: &Number, b: &Number) -> V {
    // 1÷3×3 is exactly one, but ln 5 must keep all places
    let clean = b.cleaned();
    let b = if clean.is_whole() { &clean } else { b };
    if b.zero() {
        return Ok(Number::whole(1));
    }
    if a.zero() {
        return if b.negative() { Err(Failure::DivisionByZero) } else { Ok(a.clone()) };
    }
    let exponent = a.estimate_order() * b.as_f64();
    if exponent.abs() > MAX_EXPONENT as f64 + 10.0 {
        return Err(if exponent > 0.0 { Failure::TooLarge } else { Failure::TooSmall });
    }
    if b.is_whole() {
        let v = match b.absolute().small_whole().filter(|n| *n <= 1_000_000_000_000) {
            Some(mut n) => {
                let (mut v, mut z) = (Number::whole(1), a.clone());
                loop {
                    if n & 1 == 1 {
                        v = v.times(&z);
                    }
                    n >>= 1;
                    if n == 0 {
                        break;
                    }
                    z = z.times(&z);
                }
                v
            }
            None => {
                let v = exp(&ln(&a.absolute())?.times(&b.absolute()))?;
                if a.negative() && !b.even_zeros() { v.opposite() } else { v }
            }
        };
        return if b.negative() { Number::whole(1).divided_by(&v) } else { Ok(v) }?.check_now();
    }
    if a.negative() {
        return Err(Failure::PowerOfNegative);
    }
    // An exact square root stays exact: 9^0.5
    if *b == Number::newer(5.into(), -1, true) {
        return a.root(2);
    }
    exp(&ln(a)?.times(b))
}
