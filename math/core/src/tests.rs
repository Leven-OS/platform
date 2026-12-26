// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
use crate::most::Failure;
use crate::{core, conversions, is_typing, expression, write, Core};
use std::time::Instant;

fn j(decimal_mark: u8) -> Box<Core> {
    core("/nikde/neexistuje", decimal_mark)
}
fn v(s: &str) -> String {
    let r = j(b',').evaluate(s, true);
    if r.error == Failure::NoneX {
        let moc = if r.exponent.is_empty() { String::new() } else { format!("^{}", r.exponent) };
        format!("{}{}{moc}", if r.approximate { "≈" } else { "" }, r.text.replace('\u{a0}', " "))
    } else {
        format!("{:?}", r.error).replace("Chyba::", "")
    }
}
#[track_caller]
fn ma(pairs: &[(&str, &str)]) {
    for (s, waiting) in pairs {
        assert_eq!(v(s), *waiting, "expression {s}");
    }
}
#[track_caller]
fn error(s: &str, kind: Failure) {
    assert_eq!(j(b',').evaluate(s, true).error, kind, "expression {s}");
}

#[test]
fn exact_decimal_numbers() {
    ma(&[("0,1+0,2", "0,3"), ("0.1+0.2", "0,3"), ("1,1×1,1", "1,21"), ("0,3−0,1−0,2", "0"), ("4,35×100", "435"), ("1,005×1000", "1 005"), ("5÷8", "0,625"), (",5+5,", "5,5")]);
}
#[test]
fn precedence_and_brackets() {
    ma(&[("2+3×4", "14"), ("(2+3)×4", "20"), ("2×(3+4", "14"), ("10−4−3", "3"), ("100÷10÷2", "5"), ("−3+5", "2"), ("5×−3", "−15"), ("−2^2", "−4"), ("(−2)^2", "4"), ("2^3^2", "512"), ("2^−2", "0,25"), ("−−5", "5"), ("2²+3³", "31"), ("17 mod 5", "2"), ("−7 mod 3", "2"), ("5,5mod2", "1,5")]);
}
#[test]
fn implicit_multiplication() {
    ma(&[("2(3+4)", "14"), ("(1+2)(3+4)", "21"), ("(1+2)3", "9"), ("2√9", "6"), ("2sin(30)", "1"), ("6÷2(1+2)", "9"), ("3π−2π−π", "0")]);
    error("5 3", Failure::MissingOperator);
    error("10%3", Failure::MissingOperator);
}
#[test]
fn percent_label() {
    ma(&[("200+10%", "220"), ("200−10%", "180"), ("200×10%", "20"), ("200÷10%", "2 000"), ("10%", "0,1"), ("100+50+10%", "165"), ("200+10%×5", "200,5"), ("200+(10%)", "200,1"), ("1000+21%−10%", "1 089"), ("200+−10%", "180"), ("50%^2", "0,25"), ("50%%", "0,005"), ("2×(100+10%)", "220")]);
}
#[test]
fn roots_powers_factorial() {
    ma(&[("√9", "3"), ("√2²", "2"), ("√(9+16)", "5"), ("∛27", "3"), ("∛−8", "−2"), ("√0", "0"), ("√0,25", "0,5"), ("4^0,5", "2"), ("8^(1÷3)", "2"), ("0^0", "1"), ("5!", "120"), ("0!", "1"), ("20!", "2 432 902 008 176 640 000"), ("√2", "≈1,4142135623731"), ("2^64", "18 446 744 073 709 551 616"), ("2^10%", "≈1,07177346253629"), ("√√16", "2")]);
}
#[test]
fn functions() {
    ma(&[("sin(30)", "0,5"), ("cos(60)", "0,5"), ("sin(180)", "0"), ("cos(90)", "0"), ("tg(45)", "1"), ("tan(135)", "−1"), ("sin(−90)", "−1"), ("sin(390)", "0,5"), ("asin(1)", "90"), ("asin(0,5)", "30"), ("acos(−1)", "180"), ("acos(1)", "0"), ("atg(1)", "45"), ("arctg(1E200)", "90"), ("log(1000)", "3"), ("log(0,01)", "−2"), ("log(2^10)÷log(2)", "10"), ("ln(e)", "1"), ("ln(1)", "0"), ("e^ln(5)", "5"), ("exp(0)", "1"), ("abs(−5)", "5"), ("sin(1E−50)÷sin(1E−50)", "1"), ("sin(30)²+cos(30)²", "1")]);
    let r = |s: &str| j(b'.').evaluate(s, false);
    for (s, waiting) in [("sin(π)", "0"), ("sin(pi÷6)", "0.5"), ("cos(π)", "−1"), ("sin(1000000π)", "0"), ("atan(1)×4−π", "0"), ("sin(1)", "0.841470984807897"), ("cos(1)", "0.54030230586814"), ("tan(1)", "1.5574077246549"), ("asin(0.3)", "0.304692654015398"), ("acos(0.3)", "1.2661036727795"), ("atan(3)", "1.24904577239825"), ("ln(2)", "0.693147180559945"), ("ln(0.001)", "−6.90775527898214"), ("e^10", "22026.4657948067"), ("π", "3.14159265358979"), ("e", "2.71828182845905"), ("sin(1E22)", "−0.852200849767189")] {
        assert_eq!(r(s).text.replace('\u{a0}', ""), waiting, "expression {s}");
    }
}
#[test]
fn constants_fifty_digits() {
    assert!(crate::functions::pi().digits().starts_with("31415926535897932384626433832795028841971693993751058"));
    assert!(crate::functions::e().digits().starts_with("27182818284590452353602874713526624977572470936999595"));
    let ln10 = crate::functions::ln(&crate::number::Number::whole(10)).unwrap();
    assert!(ln10.digits().starts_with("23025850929940456840179914546843642076011014886287729"));
}
#[test]
fn functions_against_f64() {
    let mut n = RandomNumber(11);
    let compute = |s: String| { let r = j(b'.').evaluate(&s, false); assert_eq!(r.error, Failure::NoneX, "{s}"); r.bare.parse::<f64>().unwrap() };
    for _ in 0..200 {
        let x = n.to_(2_000_000) as f64 / 1000.0 - 1000.0;
        let k = (x + 1000.1) / 100.0;
        let male = x / 1000.0;
        for (s, waiting) in [(format!("sin({x})"), x.sin()), (format!("cos({x})"), x.cos()), (format!("atan({x})"), x.atan()), (format!("asin({male})"), male.asin()), (format!("acos({male})"), male.acos()), (format!("ln({k})"), k.ln()), (format!("log({k})"), k.log10()), (format!("exp({k})"), k.exp()), (format!("{k}^1.7"), k.powf(1.7)), (format!("√{k}"), k.sqrt()), (format!("∛{k}"), k.cbrt())] {
            let je = compute(s.clone());
            assert!((je - waiting).abs() <= 1e-12 * waiting.abs().max(1e-3) * 10.0, "{s}: {je} a {waiting}");
        }
    }
}
#[test]
fn nonsense_tells_why() {
    use Failure as C;
    for (s, d) in [("5÷0", C::DivisionByZero), ("5÷(3−3)", C::DivisionByZero), ("0÷0", C::DivisionByZero), ("5 mod 0", C::DivisionByZero), ("0^−1", C::DivisionByZero), ("√−4", C::RootOfNegative), ("√(2−5)", C::RootOfNegative), ("(−8)^0,5", C::PowerOfNegative), ("ln(0)", C::Logarithm), ("log(−1)", C::Logarithm), ("asin(2)", C::Arc), ("acos(−1,1)", C::Arc), ("tg(90)", C::Tangent), ("tg(270)", C::Tangent), ("3,5!", C::Factorial), ("(−3)!", C::Factorial), ("5001!", C::Factorial), ("sin(1E40)", C::LargeAngle), ("", C::Blank), ("  ", C::Blank), ("5+", C::Unfinished), ("(", C::Unfinished), ("sin", C::Unfinished), ("5+×3", C::MissingNumber), ("()", C::MissingNumber), ("×3", C::MissingNumber), (",", C::MissingNumber), ("5)", C::ExtraBracket), ("1,2,3", C::TwoCommas), ("sin 5", C::MissingBracket), ("abc", C::UnknownOnes), ("5&3", C::UnknownOnes), ("1E9999999999999999999999", C::TooLarge), ("1E−9999999999999999999999", C::TooSmall), ("9^9^9^9", C::TooLarge), ("0,1^9^9^9", C::TooSmall), ("exp(1E30)", C::TooLarge), ("1E999999999×10", C::TooLarge)] {
        error(s, d);
    }
    let r = j(b',').evaluate("1+5÷0−2", true);
    assert_eq!((r.od, r.po), (3, 5), "points at ÷0");
}
#[test]
fn huge_results_immediately() {
    let t = Instant::now();
    ma(&[("9^9^9", "≈4,28124773175747 × 10^369693099"), ("1E999999999", "1 × 10^999999999"), ("1E−999999999", "1 × 10^−999999999"), ("1E900000000+1−1E900000000", "0"), ("(1+1E−30)^1E30", "≈2,71828182845905"), ("1,0000001^1E15", "≈1,04436646499527 × 10^43429446")]);
    assert_eq!(v("5000!").split(" × ").next(), Some("≈4,22857792660554"));
    for s in ["5000!×".repeat(80) + "1", "ln(2)+".repeat(80) + "1", "(".repeat(490) + "1", "−".repeat(499) + "1", "√".repeat(499) + "2", "sin(".repeat(100) + "1", "9^".repeat(240) + "9", "!".repeat(500), "3".to_string() + &"!".repeat(400), "7".repeat(500), "2^".repeat(200) + "0,5"] {
        v(&s);
    }
    assert!(t.elapsed().as_millis() < 1500, "took {:?}", t.elapsed());
}

#[test]
fn number_writing() {
    ma(&[("1234567,891", "1 234 567,891"), ("999", "999"), ("1000", "1 000"), ("0,000001", "0,000001"), ("0,0000001", "1 × 10^−7"), ("1÷3", "≈0,333333333333333"), ("2÷3", "≈0,666666666666667"), ("1÷3×3", "1"), ("1÷3+1÷3+1÷3", "1"), ("10^21", "1 × 10^21"), ("10^20", "100 000 000 000 000 000 000"), ("−1234", "−1 234"), ("123456789012345678×1,5", "185 185 183 518 518 517"), ("10^20÷3", "≈33 333 333 333 333 333 333"), ("007", "7"), ("2E3", "2 000"), ("2,5E−3", "0,0025"), ("2e", "≈5,43656365691809"), ("−0", "0")]);
}
#[test]
fn continuation_full_precision() {
    let mut k = j(b',');
    let r = k.confirm("1÷3", true);
    assert_eq!(r.bare, "0,333333333333333");
    assert_eq!(k.evaluate(&format!("{}×3", r.bare), true).text, "1");
    let r = k.confirm("−2÷3", true);
    assert_eq!(k.evaluate(&format!("{}×3", r.bare), true).text, "−2");
    let r = k.confirm("9^99+1÷3", true);
    assert!(k.evaluate(&format!("{}−9^99", r.bare), true).error == Failure::NoneX);
}

fn write_out(key_caps: &[&str]) -> String {
    key_caps.iter().fold(String::new(), |t, k| modify(&t, t.chars().count(), t.chars().count(), k))
}
fn modify(t: &str, od: usize, po: usize, k: &str) -> String {
    let u = is_typing::keystroke(t, od, po, k, ',');
    let z: Vec<char> = t.chars().collect();
    z[..u.od].iter().collect::<String>() + &u.to_insert + &z[u.po..].iter().collect::<String>()
}
#[test]
fn typing_repairs_typos() {
    for (k, waiting) in [(&["5", "+", "×", "3"][..], "5×3"), (&["5", "×", "-", "3"], "5×−3"), (&["5", "×", "−", "+", "3"], "5+3"), (&["×", "5"], "5"), (&["−", "5"], "−5"), (&["−", "×", "5"], "−5"), (&["0", "5"], "5"), (&["0", ",", "5"], "0,5"), (&[".", "5", ".", "2"], "0,52"), (&["1", "0", "0"], "100"), (&["1", ",", "0", "0", "5"], "1,005"), (&["()", "2", "+", "3", "()", "×", "4"], "(2+3)×4"), (&["()", "()", "2"], "((2"), (&[")", "5"], "5"), (&["%", "5", "%"], "5%"), (&["2", "E", "−", "3"], "2E−3"), (&["2", "E", "3", ",", "E"], "2E3"), (&["E"], ""), (&["sin(", "3", "0", ")"], "sin(30)"), (&["sin(", "erase"], ""), (&["5", "mod", "3"], "5mod3"), (&["5", "mod", "erase"], "5"), (&["5", "mod", "+"], "5+"), (&["5", "^(−1)"], "5^(−1)"), (&["P", "i", " ", "š", "&"], "pi"), (&["erase"], ""), (&["p", "i", "/", "2"], "pi÷2")] {
        assert_eq!(write_out(k), waiting, "{k:?}");
    }
    assert_eq!(modify("200+10", 1, 1, "5"), "2500+10");
    assert_eq!(modify("200+10", 0, 3, "7"), "7+10");
    assert_eq!(modify("200+10", 4, 6, "erase"), "200+");
    assert_eq!(modify("1,5", 3, 3, ","), "1,5");
    assert_eq!(modify("15", 1, 1, ","), "1,5");
}
#[test]
fn clipboard() {
    let cs = |s: &str| is_typing::pasted(s, ',');
    let en = |s: &str| is_typing::pasted(s, '.');
    for (s, waiting) in [("1 234,50", "1234,50"), ("1\u{a0}234\u{202f}567,5", "1234567,5"), ("1.234,5", "1234,5"), ("1,234.5", "1234,5"), ("1.234.567", "1234567"), ("1,234,567.89", "1234567,89"), ("3.14", "3,14"), ("1 234,50 Kč", "1234,50"), ("€ 12,5", "12,5"), ("Cena: 1 299 Kč", "1299"), ("  -5 ", "−5"), ("12*3/4", "12×3÷4"), ("=5+3", "5+3"), ("5+3=", "5+3"), ("1.5e-7", "1,5E−7"), ("sin(30)", "sin(30)"), ("ahoj", ""), ("", ""), ("5 Kč + 3 Kč", ""), ("120 km²", "120"), ("2π", "2π"), ("1'000", "1000"), ("50 %", "50%")] {
        assert_eq!(cs(s), waiting, "{s}");
    }
    assert_eq!(en("1,234"), "1234");
    assert_eq!(en("1,5"), "1.5");
    assert_eq!(en("1,234.50"), "1234.50");
}
#[test]
fn unit_conversions() {
    let k = j(b',');
    for (s, cat, z, na, waiting) in [("5", "len", "km", "mi", "3,106855961"), ("1", "len", "mi", "km", "1,609344"), ("1", "len", "in", "cm", "2,54"), ("100", "temperature", "C", "F", "212"), ("32", "temperature", "F", "C", "0"), ("−40", "temperature", "C", "F", "−40"), ("0", "temperature", "K", "C", "−273,15"), ("36,6", "temperature", "C", "F", "97,88"), ("1", "mass", "lb", "kg", "0,45359237"), ("25", "mass", "dkg", "g", "250"), ("1", "volume", "gal", "l", "3,785411784"), ("1", "volume", "m3", "l", "1 000"), ("1", "area", "ha", "m2", "10 000"), ("100", "speed", "kmh", "ms", "27,77777778"), ("10", "speed", "ms", "kmh", "36"), ("1", "speed", "kn", "kmh", "1,852"), ("1", "time", "d", "min", "1 440"), ("1", "data", "GiB", "MB", "1 073,741824"), ("8", "data", "bit", "B", "1"), ("2+3", "len", "m", "cm", "500")] {
        assert_eq!(k.convert(s, true, cat, z, na).text.replace('\u{a0}', " "), waiting, "{s} {z} to {na}");
    }
    assert_eq!(k.convert("−300", true, "temperature", "C", "K").error, Failure::AbsoluteZero);
    for cat in conversions::category() {
        let units = conversions::units(&cat);
        assert!(units.len() > 1 && units.len() <= 10);
        for a in &units {
            for b in &units {
                let c = crate::number::Number::from_text("12.34").unwrap();
                let back = conversions::convert(&conversions::convert(&c, &cat, a, b).unwrap(), &cat, b, a).unwrap();
                assert_eq!(write::write(&back, ',', 15).text, "12,34", "{cat} {a} {b}");
            }
        }
    }
}

struct Folder(std::path::PathBuf);
impl Folder {
    fn fresh_one(name: &str) -> Self {
        let p = std::env::temp_dir().join(format!("kalkulacka-{name}-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&p);
        Folder(p)
    }
    fn core(&self, d: u8) -> Box<Core> {
        core(self.0.to_str().unwrap(), d)
    }
}
impl Drop for Folder {
    fn drop(&mut self) {
        let _ = std::fs::remove_dir_all(&self.0);
    }
}
#[test]
fn history_survives_restart() {
    let s = Folder::fresh_one("history");
    let mut a = s.core(b',');
    a.confirm("0,1+0,2", true);
    a.confirm("0,1+0,2", true);
    a.confirm("1÷3", false);
    a.confirm("5÷0", true);
    assert!(a.saved());
    let mut b = s.core(b'.');
    let h = b.history();
    assert_eq!(h.iter().map(|r| (r.expression.as_str(), r.text.as_str(), r.degree)).collect::<Vec<_>>(), [("1÷3", "0.333333333333333", false), ("0.1+0.2", "0.3", true)]);
    assert_eq!(b.evaluate("0.333333333333333×3", true).text, "1");
    b.confirm("7×7", true);
    a.confirm("8×8", true);
    assert_eq!(s.core(b',').history().len(), 4);
    a.erase_row(0);
    assert_eq!(a.history()[0].text, "49");
    a.erase_history();
    assert!(a.history().is_empty() && s.core(b',').history().is_empty() && a.can_restore());
    a.restore_history();
    assert_eq!(s.core(b',').history().len(), 3);
    for i in 0..250 {
        a.confirm(&format!("{i}+1"), true);
    }
    assert_eq!(s.core(b',').history().len(), 200);
}
#[test]
fn damaged_history() {
    let s = Folder::fresh_one("poskozena");
    std::fs::create_dir_all(&s.0).unwrap();
    std::fs::write(s.0.join("history"), b"\xff\x00nesmysl\t\n").unwrap();
    let mut a = s.core(b',');
    assert!(a.history().is_empty() && s.0.join("history.poskozeno").exists());
    a.confirm("1+1", true);
    let mut t = std::fs::read_to_string(s.0.join("history")).unwrap();
    t += "S\tnic\t1+1\nS\n\nS\t5E99999999999\tx\nR\t25E-1~\t5÷2\n";
    std::fs::write(s.0.join("history"), t).unwrap();
    assert_eq!(s.core(b',').history().len(), 2);
}
#[test]
fn expression_look() {
    assert_eq!(is_typing::design("1234+5%"), [4, 0, 0, 8, 9, 4, 1]);
    assert_eq!(is_typing::design("5×−3"), [8, 9, 1, 0]);
    assert_eq!(is_typing::design("sin(2)"), [2, 2, 2, 1, 0, 1]);
    assert_eq!(is_typing::pretty("1234+5%−sin(2)"), "1\u{a0}234\u{a0}+\u{a0}5\u{a0}%\u{a0}−\u{a0}sin(2)");
    assert_eq!(is_typing::design("7mod2"), [8, 1, 1, 9, 0]);
}

struct RandomNumber(u64);
impl RandomNumber {
    fn to_(&mut self, n: usize) -> usize {
        self.0 ^= self.0 << 13;
        self.0 ^= self.0 >> 7;
        self.0 ^= self.0 << 17;
        (self.0 >> 11) as usize % n
    }
}
#[test]
fn random_inputs() {
    let segments = ["0", "1", "9", "3,7", "1E99", "1E−99", "1E999999999", "0,0001", "π", "e", "+", "−", "×", "÷", "^", "mod", "(", ")", "(", ")", "!", "%", "²", "³", "√", "∛", "sin(", "cos(", "tg(", "asin(", "acos(", "atg(", "ln(", "log(", "exp(", "abs(", ",", " ", "x", "E", "🙂", "\u{301}", "\0", "ž"];
    let mut n = RandomNumber(0x9e37_79b9_7f4a_7c15);
    let k = j(b',');
    let (mut max_length, mut significant_digits) = (std::time::Duration::ZERO, 0);
    for i in 0..60_000 {
        let s: String = (0..1 + n.to_(if i % 50 == 0 { 200 } else { 9 })).map(|_| segments[n.to_(segments.len())]).collect();
        let t = Instant::now();
        let r = k.evaluate(&s, i % 2 == 0);
        max_length = max_length.max(t.elapsed());
        let len = s.chars().count();
        assert!(r.od <= r.po && r.po <= len, "{s}");
        if r.error == Failure::NoneX {
            significant_digits += 1;
            assert_eq!(k.evaluate(&r.bare, true).error, Failure::NoneX, "{s} → {}", r.bare);
        } else {
            assert!(r.text.is_empty());
        }
        assert_eq!(is_typing::design(&s).len(), len);
        let (a, b, key_cap) = (n.to_(len + 3), n.to_(len + 3), segments[n.to_(segments.len())]);
        let u = is_typing::keystroke(&s, a, b, if i % 5 == 0 { "erase" } else { key_cap }, ',');
        assert!(u.od <= u.po && u.po <= len);
        is_typing::pasted(&s, '.');
    }
    assert!(significant_digits > 3000, "only {significant_digits} valid");
    assert!(max_length.as_millis() < 200, "longest {max_length:?}");
}
#[test]
fn random_arithmetic() {
    let mut n = RandomNumber(77);
    let k = j(b'.');
    for _ in 0..3000 {
        let mut c = || n.to_(2_000_000) as i128 - 1_000_000;
        let (a, b, d) = (c(), c(), c());
        let r = k.evaluate(&format!("({a})×({b})+({d})−({b})"), true);
        assert_eq!(r.bare, (a * b + d - b).to_string());
        let s = |x: i128| format!("({}{}.{:02})", if x < 0 { "-" } else { "" }, x.abs() / 100, x.abs() % 100);
        assert_eq!(k.evaluate(&format!("({}+{}−{})×100", s(a), s(b), s(d)), true).bare, (a + b - d).to_string());
    }
}
#[test]
fn version_not_blank() {
    assert!(!super::version().is_empty());
    let _ = expression::MAX_LENGTH;
}

fn r(s: &str) -> String {
    crate::quick::quick(s, b',').text.replace('\u{a0}', " ")
}
#[test]
fn quick_examples() {
    for (s, waiting) in [
        ("5+3", "5 + 3 = 8"), ("12*3,5", "12 × 3,5 = 42"), ("3x4", "3 × 4 = 12"), ("15 % z 200", "15 % × 200 = 30"), ("200 + 21 %", "200 + 21 % = 242"),
        ("1 234 + 6=", "1 234 + 6 = 1 240"), ("100/8", "100 ÷ 8 = 12,5"), ("(2+3)*4", "(2 + 3) × 4 = 20"), ("sqrt(16)", "sqrt(16) = 4"), ("2^10", "2^10 = 1 024"),
    ] {
        assert_eq!(r(s), waiting, "query {s}");
    }
    assert_eq!(crate::quick::quick("2500 * 2", b',').bare, "5000");
}
#[test]
fn quick_conversions() {
    for (s, waiting) in [
        ("5 mil na km", "5 mi = 8,04672 km"), ("5 mi", "5 mi = 8,04672 km"), ("100 F", "100 °F ≈ 37,77777778 °C"), ("20 °C na F", "20 °C = 68 °F"), ("20 stupňů celsia na fahrenheity", "20 °C = 68 °F"),
        ("5 in to cm", "5 in = 12,7 cm"), ("5 in in cm", "5 in = 12,7 cm"), ("2 m2 na cm2", "2 m² = 20 000 cm²"), ("2,5 kg na dkg", "2,5 kg = 250 dkg"), ("90 min na hodiny", "90 min = 1,5 h"),
        ("100 km/h na m/s", "100 km/h ≈ 27,77777778 m/s"), ("1 gb na mb", "1 GB = 1 000 MB"), ("3 palce", "3 in = 7,62 cm"), ("5km na mile", "5 km ≈ 3,106855961 mi"),
    ] {
        assert_eq!(r(s), waiting, "query {s}");
    }
}
#[test]
fn quick_not_example() {
    for s in ["2026-12-25", "12/2026", "14:30", "608-123-456", "+420608123456", "608 123 456", "50 %", "2026", "smlouva 2026", "7zip", "mp3", "e5", "log 2026", "5 km", "5 km na kg", "zprava-2", "e-2", "5+", "5/0", "faktura 5+3", "24.12.2026", "h2o", "4k", "1-02", "covid-19", "office 365", "i7", "3d", ""] {
        assert_eq!(r(s), "", "query {s}");
    }
}
