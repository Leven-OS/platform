// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

use crate::number::Number;
use crate::functions as f;
use crate::most::Failure;

pub const MAX_LENGTH: usize = 500;
const MAX_DEPTH: usize = 120;

#[derive(Debug, PartialEq, Clone)]
pub struct Problem {
    pub kind: Failure,
    pub od: usize,
    pub po: usize,
}

#[derive(Debug, PartialEq, Clone, Copy)]
pub enum Functions { Sin, Cos, Tan, Asin, Acos, Atan, Ln, Log, Exp, Abs, Root, Third }

#[derive(Debug, PartialEq, Clone)]
enum Kind { Number(String), Character(char), Pi, E, Mod, Functions(Functions) }

struct Band { co: Kind, od: usize, po: usize }

fn word(s: &str) -> Option<Kind> {
    use Functions::*;
    Some(match s {
        "pi" => Kind::Pi,
        "e" => Kind::E,
        "mod" => Kind::Mod,
        _ => Kind::Functions(match s {
            "sin" => Sin,
            "cos" => Cos,
            "tan" | "tg" => Tan,
            "asin" | "arcsin" => Asin,
            "acos" | "arccos" => Acos,
            "atan" | "atg" | "arctan" | "arctg" => Atan,
            "ln" => Ln,
            "log" => Log,
            "exp" => Exp,
            "abs" => Abs,
            "sqrt" => Root,
            "cbrt" => Third,
            _ => return None,
        }),
    })
}
pub fn known_word(s: &str) -> bool {
    word(s).is_some()
}

/// End of the number starting at i; only capital E is an exponent, e is Euler's number
pub fn number_end(z: &[char], mut i: usize) -> usize {
    while i < z.len() && (z[i].is_ascii_digit() || z[i] == '.' || z[i] == ',') {
        i += 1;
    }
    if z.get(i) == Some(&'E') {
        let j = i + 1 + usize::from(matches!(z.get(i + 1), Some('-' | '−' | '+')));
        if z.get(j).is_some_and(char::is_ascii_digit) {
            i = j;
            while i < z.len() && z[i].is_ascii_digit() {
                i += 1;
            }
        }
    }
    i
}

fn split(text: &str) -> Result<Vec<Band>, Problem> {
    let z: Vec<char> = text.chars().take(MAX_LENGTH + 1).collect();
    if z.len() > MAX_LENGTH {
        return Err(Problem { kind: Failure::LongText, od: 0, po: 0 });
    }
    let (mut v, mut i) = (Vec::new(), 0);
    while i < z.len() {
        let od = i;
        let co = match z[i] {
            c if c.is_whitespace() => {
                i += 1;
                continue;
            }
            '0'..='9' | '.' | ',' => {
                i = number_end(&z, i);
                let s: String = z[od..i].iter().map(|c| match c { ',' => '.', '−' => '-', c => *c }).collect();
                let kind = if s.matches('.').count() > 1 { Failure::TwoCommas } else if s == "." { Failure::MissingNumber } else { Failure::NoneX };
                if kind != Failure::NoneX {
                    return Err(Problem { kind, od, po: i });
                }
                i -= 1;
                Kind::Number(s)
            }
            c if c.is_ascii_alphabetic() => {
                while i < z.len() && z[i].is_ascii_alphabetic() {
                    i += 1;
                }
                let s: String = z[od..i].iter().collect();
                i -= 1;
                word(&s.to_ascii_lowercase()).ok_or(Problem { kind: Failure::UnknownOnes, od, po: i + 1 })?
            }
            'π' => Kind::Pi,
            '√' => Kind::Functions(Functions::Root),
            '∛' => Kind::Functions(Functions::Third),
            '*' | '×' | '·' => Kind::Character('×'),
            '/' | '÷' | ':' => Kind::Character('÷'),
            '-' | '−' => Kind::Character('−'),
            c @ ('+' | '^' | '(' | ')' | '!' | '%' | '²' | '³') => Kind::Character(c),
            _ => return Err(Problem { kind: Failure::UnknownOnes, od, po: od + 1 }),
        };
        i += 1;
        v.push(Band { co, od, po: i });
    }
    Ok(v)
}

struct Parsing<'a> {
    d: Vec<Band>,
    i: usize,
    degree: bool,
    depth: usize,
    /// Earlier results in full precision, keyed by how they were shown
    memory: &'a dyn Fn(&str) -> Option<Number>,
}
type V = Result<Number, Problem>;

/// Evaluates an expression, closing unfinished parentheses
pub fn compute(text: &str, degree: bool, memory: &dyn Fn(&str) -> Option<Number>) -> V {
    let d = split(text)?;
    if d.is_empty() {
        return Err(Problem { kind: Failure::Blank, od: 0, po: 0 });
    }
    let mut r = Parsing { d, i: 0, degree, depth: 0, memory };
    let v = r.expression()?;
    match r.d.get(r.i) {
        None => Ok(v),
        Some(d) => Err(Problem { kind: if d.co == Kind::Character(')') { Failure::ExtraBracket } else { Failure::MissingOperator }, od: d.od, po: d.po }),
    }
}

impl Parsing<'_> {
    fn character(&self) -> Option<char> {
        match self.d.get(self.i) { Some(Band { co: Kind::Character(c), .. }) => Some(*c), _ => None }
    }
    /// Error over the tokens from the given one to the last read
    fn problem(&self, od: usize, kind: Failure) -> Problem {
        let latest = self.i.max(od + 1).min(self.d.len());
        Problem { kind, od: self.d[od].od, po: self.d[latest - 1].po }
    }
    fn done(&self, od: usize, v: Result<Number, Failure>) -> V {
        v.and_then(Number::check_now).map_err(|kind| self.problem(od, kind))
    }
    fn go_deeper(&mut self) -> Result<(), Problem> {
        self.depth += 1;
        if self.depth > MAX_DEPTH { Err(Problem { kind: Failure::LongText, od: 0, po: 0 }) } else { Ok(()) }
    }

    fn expression(&mut self) -> V {
        self.go_deeper()?;
        let mut v = self.clen()?.0;
        while let Some(c @ ('+' | '−')) = self.character() {
            let od = self.i;
            self.i += 1;
            let (mut b, percent) = self.clen()?;
            if percent {
                b = v.times(&b);
            }
            v = self.done(od, Ok(if c == '+' { v.plus(&b) } else { v.minus(&b) }))?;
        }
        self.depth -= 1;
        Ok(v)
    }

    /// Second value: the term is only a percentage, like 10 %
    fn clen(&mut self) -> Result<(Number, bool), Problem> {
        let (mut v, mut percent) = self.factor()?;
        loop {
            let od = self.i;
            let co = match self.d.get(od).map(|d| &d.co) {
                Some(Kind::Character(c @ ('×' | '÷'))) => *c,
                Some(Kind::Mod) => 'm',
                Some(Kind::Character('(') | Kind::Pi | Kind::E | Kind::Functions(_) | Kind::Number(_)) if self.works_without_sign() => ' ',
                _ => return Ok((v, percent)),
            };
            if co != ' ' {
                self.i += 1;
            }
            let b = self.factor()?.0;
            percent = false;
            let r = match co { '÷' => v.divided_by(&b), 'm' => v.remainder(&b), _ => Ok(v.times(&b)) };
            v = self.done(od, r)?;
        }
    }
    fn works_without_sign(&self) -> bool {
        let pred = &self.d[self.i - 1].co;
        match self.d[self.i].co {
            // 2π3 and (1+2)3 multiply, 5 3 and 10%3 do not
            Kind::Number(_) => matches!(pred, Kind::Pi | Kind::E | Kind::Character(')')),
            _ => *pred != Kind::Character('%'),
        }
    }

    fn factor(&mut self) -> Result<(Number, bool), Problem> {
        self.go_deeper()?;
        let r = match self.character() {
            Some(c @ ('+' | '−')) => {
                self.i += 1;
                let (v, p) = self.factor()?;
                (if c == '−' { v.opposite() } else { v }, p)
            }
            _ => {
                let od = self.i;
                let v = self.base()?;
                let percent = self.character() != Some('^') && self.d[self.i - 1].co == Kind::Character('%');
                if self.character() == Some('^') {
                    self.i += 1;
                    let b = self.factor()?.0;
                    (self.done(od, f::power(&v, &b))?, false)
                } else {
                    (v, percent)
                }
            }
        };
        self.depth -= 1;
        Ok(r)
    }

    fn base(&mut self) -> V {
        let od = self.i;
        let mut v = self.atom()?;
        while let Some(c @ ('!' | '%' | '²' | '³')) = self.character() {
            self.i += 1;
            let r = match c {
                '!' => v.factorial(),
                '%' => v.divided_by(&Number::whole(100)),
                '²' => Ok(v.times(&v)),
                _ => Ok(v.times(&v).times(&v)),
            };
            v = self.done(od, r)?;
        }
        Ok(v)
    }

    fn atom(&mut self) -> V {
        let od = self.i;
        let Some(d) = self.d.get(od) else {
            let po = self.d.last().map_or(0, |d| d.po);
            return Err(Problem { kind: Failure::Unfinished, od: po, po });
        };
        self.i += 1;
        match &d.co {
            Kind::Number(s) => match (self.memory)(s) {
                Some(c) => Ok(c),
                None => {
                    let v = Number::from_text(s);
                    self.done(od, v)
                }
            },
            Kind::Pi => Ok(f::pi()),
            Kind::E => Ok(f::e()),
            Kind::Character('(') => self.in_brackets(),
            Kind::Functions(g) => {
                let g = *g;
                let v = if self.character() == Some('(') {
                    self.i += 1;
                    self.in_brackets()?
                } else if matches!(g, Functions::Root | Functions::Third) {
                    self.go_deeper()?;
                    let minus = self.character() == Some('−');
                    self.i += usize::from(minus);
                    let v = self.atom()?;
                    self.depth -= 1;
                    if minus { v.opposite() } else { v }
                } else {
                    let kind = if self.i == self.d.len() { Failure::Unfinished } else { Failure::MissingBracket };
                    return Err(self.problem(od, kind));
                };
                let s = self.degree;
                self.done(od, match g {
                    Functions::Sin => f::sin(&v, s),
                    Functions::Cos => f::cos(&v, s),
                    Functions::Tan => f::tan(&v, s),
                    Functions::Asin => f::asin(&v, s),
                    Functions::Acos => f::acos(&v, s),
                    Functions::Atan => f::atan(&v, s),
                    Functions::Ln => f::ln(&v),
                    Functions::Log => f::log(&v),
                    Functions::Exp => f::exp(&v),
                    Functions::Abs => Ok(v.absolute()),
                    Functions::Root => v.root(2),
                    Functions::Third => v.root(3),
                })
            }
            _ => Err(self.problem(od, Failure::MissingNumber)),
        }
    }
    fn in_brackets(&mut self) -> V {
        let v = self.expression()?;
        match self.d.get(self.i) {
            Some(Band { co: Kind::Character(')'), .. }) => self.i += 1,
            Some(_) => return Err(self.problem(self.i, Failure::MissingOperator)),
            None => {}
        }
        Ok(v)
    }
}
