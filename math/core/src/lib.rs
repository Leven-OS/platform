// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//! Calculator core without Qt: expression, evaluation, formatting, conversions, history

mod number;
mod functions;
mod history;
mod conversions;
mod is_typing;
mod quick;
#[cfg(test)]
mod tests;
mod expression;
mod write;

use number::Number;
use history::{History, Record};
use std::collections::HashMap;
use expression::Problem;

#[cxx::bridge(namespace = "core")]
mod most {
    #[derive(Debug)]
    enum Failure {
        NoneX,
        Blank,
        Unfinished,
        MissingNumber,
        MissingOperator,
        MissingBracket,
        ExtraBracket,
        UnknownOnes,
        TwoCommas,
        LongText,
        DivisionByZero,
        RootOfNegative,
        PowerOfNegative,
        Logarithm,
        Arc,
        Tangent,
        LargeAngle,
        Factorial,
        TooLarge,
        TooSmall,
        AbsoluteZero,
    }
    struct Outcome {
        error: Failure,
        /// Error position in the expression, in characters
        od: usize,
        po: usize,
        text: String,
        exponent: String,
        bare: String,
        approximate: bool,
    }
    struct Adjustment {
        od: usize,
        po: usize,
        to_insert: String,
    }
    struct Line {
        expression: String,
        pretty: String,
        text: String,
        exponent: String,
        bare: String,
        approximate: bool,
        degree: bool,
    }
    /// Search answer: the whole line and the bare number for copying
    struct Quick {
        je: bool,
        text: String,
        bare: String,
    }
    extern "Rust" {
        type Core;
        fn version() -> String;
        fn quick(text: &str, decimal_mark: u8) -> Quick;
        fn core(folder: &str, decimal_mark: u8) -> Box<Core>;
        fn evaluate(self: &Core, expression: &str, degree: bool) -> Outcome;
        fn confirm(self: &mut Core, expression: &str, degree: bool) -> Outcome;
        fn convert(self: &Core, expression: &str, degree: bool, category: &str, z: &str, na: &str) -> Outcome;
        fn keystroke(self: &Core, expression: &str, od: usize, po: usize, key_cap: &str) -> Adjustment;
        fn pasted(self: &Core, text: &str) -> String;
        fn history(self: &Core) -> Vec<Line>;
        fn erase_row(self: &mut Core, order: usize);
        fn erase_history(self: &mut Core);
        fn restore_history(self: &mut Core);
        fn can_restore(self: &Core) -> bool;
        fn saved(self: &Core) -> bool;
        fn design(text: &str) -> Vec<u8>;
        fn category() -> Vec<String>;
        fn units(category: &str) -> Vec<String>;
    }
}

use most::{Failure, Line, Adjustment, Outcome};
use conversions::{units, category};
use is_typing::design;
use quick::quick;

fn version() -> String {
    env!("CARGO_PKG_VERSION").to_string()
}

const SIGNIFICANT_DIGITS: i64 = 15;
const CONVERSION_DIGITS: i64 = 10;

pub struct Core {
    decimal_mark: char,
    history: History,
    memory: HashMap<String, Number>,
}

fn core(folder: &str, decimal_mark: u8) -> Box<Core> {
    let mut j = Core { decimal_mark: if decimal_mark == b',' { ',' } else { '.' }, history: History::fresh_one(folder), memory: HashMap::new() };
    for z in j.history.records.clone() {
        j.remember(&z.result);
    }
    Box::new(j)
}

impl Core {
    fn remember(&mut self, c: &Number) {
        let c = c.absolute();
        let z = write::write(&c, '.', SIGNIFICANT_DIGITS);
        if z.approximate {
            self.memory.insert(z.canonical, c);
        }
    }
    fn compute(&self, expression: &str, degree: bool) -> Result<Number, Problem> {
        expression::compute(expression, degree, &|s| self.memory.get(s).cloned())
    }
    fn reveal(&self, v: Result<Number, Problem>, significant_digits: i64) -> Outcome {
        match v {
            Ok(c) => {
                let z = write::write(&c, self.decimal_mark, significant_digits);
                Outcome { error: Failure::NoneX, od: 0, po: 0, text: z.text, exponent: z.exponent, bare: self.local_time(&z.canonical), approximate: z.approximate }
            }
            Err(p) => Outcome { error: p.kind, od: p.od, po: p.po, text: String::new(), exponent: String::new(), bare: String::new(), approximate: false },
        }
    }
    fn local_time(&self, s: &str) -> String {
        s.replace('.', &self.decimal_mark.to_string())
    }

    fn evaluate(&self, expression: &str, degree: bool) -> Outcome {
        self.reveal(self.compute(expression, degree), SIGNIFICANT_DIGITS)
    }
    fn confirm(&mut self, expression: &str, degree: bool) -> Outcome {
        let v = self.compute(expression, degree);
        if let Ok(c) = &v {
            self.remember(c);
            self.history.add(Record { expression: expression.replace(',', "."), result: c.clone(), degree });
        }
        self.reveal(v, SIGNIFICANT_DIGITS)
    }
    fn convert(&self, expression: &str, degree: bool, category: &str, z: &str, na: &str) -> Outcome {
        let po = expression.chars().count();
        let v = self.compute(expression, degree).and_then(|c| conversions::convert(&c, category, z, na).map_err(|kind| Problem { kind, od: 0, po }));
        self.reveal(v, CONVERSION_DIGITS)
    }
    fn keystroke(&self, expression: &str, od: usize, po: usize, key_cap: &str) -> Adjustment {
        is_typing::keystroke(expression, od, po, key_cap, self.decimal_mark)
    }
    fn pasted(&self, text: &str) -> String {
        is_typing::pasted(text, self.decimal_mark)
    }
    fn history(&self) -> Vec<Line> {
        self.history.records.iter().rev().map(|z| {
            let v = write::write(&z.result, self.decimal_mark, SIGNIFICANT_DIGITS);
            let expression = self.local_time(&z.expression);
            Line { pretty: is_typing::pretty(&expression), expression, text: v.text, exponent: v.exponent, bare: self.local_time(&v.canonical), approximate: v.approximate, degree: z.degree }
        }).collect()
    }
    fn erase_row(&mut self, order: usize) {
        if let Some(z) = self.history.records.iter().rev().nth(order).cloned() {
            self.history.erase(&z);
        }
    }
    fn erase_history(&mut self) {
        self.history.erase_everything();
    }
    fn restore_history(&mut self) {
        self.history.undo();
    }
    fn can_restore(&self) -> bool {
        self.history.can_restore()
    }
    fn saved(&self) -> bool {
        self.history.saved
    }
}
