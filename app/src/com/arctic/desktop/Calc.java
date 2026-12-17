package com.arctic.desktop;

import java.math.BigDecimal;
import java.math.MathContext;

/** Small calculator for the search panel: + - * / % ^ and parentheses. */
final class Calc {
    private final String s;
    private int i;

    private Calc(String s) {
        this.s = s;
    }

    static String tryEval(String q) {
        String s = q.replace('×', '*').replace('÷', '/').replace(',', '.').replace(" ", "");
        if (s.startsWith("=")) s = s.substring(1);
        if (s.isEmpty() || !s.matches("[0-9.+\\-*/%^()]+")) return null;
        if (!s.matches(".*\\d.*")) return null;
        // Needs a binary operator: "12" or "-5" alone is not a calculation.
        if (!s.substring(1).matches(".*[+\\-*/%^].*") && !s.contains("(")) return null;
        try {
            Calc c = new Calc(s);
            double v = c.expr();
            if (c.i != s.length() || Double.isNaN(v) || Double.isInfinite(v)) return null;
            return format(v);
        } catch (RuntimeException e) {
            return null;
        }
    }

    static String format(double v) {
        if (Math.abs(v - Math.rint(v)) < 1e-9 && Math.abs(v) < 1e15) return Long.toString(Math.round(v));
        return new BigDecimal(v).round(new MathContext(12)).stripTrailingZeros().toPlainString();
    }

    private char peek() {
        return i < s.length() ? s.charAt(i) : '\0';
    }

    private double expr() {
        double v = term();
        while (true) {
            char c = peek();
            if (c == '+') { i++; v += term(); }
            else if (c == '-') { i++; v -= term(); }
            else return v;
        }
    }

    private double term() {
        double v = power();
        while (true) {
            char c = peek();
            if (c == '*') { i++; v *= power(); }
            else if (c == '/') { i++; v /= power(); }
            else if (c == '%') { i++; v %= power(); }
            else return v;
        }
    }

    private double power() {
        double b = unary();
        if (peek() == '^') {
            i++;
            return Math.pow(b, power());
        }
        return b;
    }

    private double unary() {
        char c = peek();
        if (c == '-') { i++; return -unary(); }
        if (c == '+') { i++; return unary(); }
        return primary();
    }

    private double primary() {
        if (peek() == '(') {
            i++;
            double v = expr();
            if (peek() != ')') throw new IllegalArgumentException();
            i++;
            return v;
        }
        int start = i;
        while (Character.isDigit(peek()) || peek() == '.') i++;
        if (start == i) throw new IllegalArgumentException();
        return Double.parseDouble(s.substring(start, i));
    }
}
