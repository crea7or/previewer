//! Rust sample
use std::collections::HashMap;

#[derive(Debug, Clone)]
pub struct Parser<'a> {
    input: &'a str,
    seen: HashMap<String, usize>,
}

/* outer /* nested */ still a comment */
impl<'a> Parser<'a> {
    pub fn parse(&mut self) -> Result<u32, ParseError> {
        let raw = r#"raw "quoted" text"#;
        for i in 0..10 {
            println!("{i}: {}", raw.len());
        }
        match self.input.chars().next() {
            Some('x') => Ok(0xFF_u32),
            _ => Err(ParseError::Empty),
        }
    }
}
