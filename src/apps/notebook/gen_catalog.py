#!/usr/bin/env python3
"""Emit assets/math library and notebook_catalog.c from the Math.html stations.

Sources: ../edu/math-engine.js (stations I-XXI) and ../edu/math-special.js
(the Jahnke-Emde-Losch sections those stations draw). Each part becomes one
Mathematica statement. The expr is what the visualizer samples.
"""
import os

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
LIB = os.path.join(ROOT, "assets", "math", "lib")
CAT = os.path.join(os.path.dirname(__file__), "notebook_catalog.c")

# kind: S surface graph, C real curve, O complex orbit (re, im)
# (tag, kind, x0, x1, y0, y1, expr, formula)
S, C, O = "S", "C", "O"

STATIONS = [
("01_trigonometric.bmf", "I", "TRIGONOMETRIC FUNCTIONS",
 "Trigonometric Functions: Circular Waves and Inverse Branches", [
  ("3D Wave Relief", S, -6, 6, -6, 6,
   "Sin[x]*Cos[y]+0.18*Sin[2*x-y]",
   "z(x,y)=sin(x)*cos(y)+0.18*sin(2x-y)"),
  ("2D Circular", C, -6.2832, 6.2832, -4, 4,
   "Sin[x]",
   "sec x=1/cos x    tan(x+pi)=tan x"),
  ("2D Inverses", C, -1, 1, -1.6, 1.6,
   "ArcSin[x]",
   "arcsin x+arccos x=pi/2"),
]),
("02_hyperbolic.bmf", "II", "HYPERBOLIC FUNCTIONS",
 "Hyperbolic Functions: Catenary, Inverses and Gudermannian", [
  ("3D Saddle", S, -2.5, 2.5, -2.5, 2.5,
   "(x*x-y*y)*Sech[Sqrt[x*x+y*y]]",
   "sinh x=(e^x-e^(-x))/2    cosh x=(e^x+e^(-x))/2"),
  ("2D Catenary", C, -2.2, 2.2, -1.5, 4,
   "Cosh[x]",
   "cosh^2 x-sinh^2 x=1"),
  ("2D gd(x)", C, -3, 3, -1.6, 1.6,
   "2*ArcTan[Exp[x]]-Pi/2",
   "tan(gd x)=sinh x"),
]),
("03_complex_trig.bmf", "III", "COMPLEX TRIG AND HYPERBOLIC",
 "Complex Trigonometric and Hyperbolic Reliefs", [
  ("3D |sin z|", S, -3.2, 3.2, -1.6, 1.6,
   "Abs[Sin[x+I*y]]",
   "|sin(x+iy)|^2=sin^2 x+sinh^2 y"),
  ("3D |tan z|", S, -3.2, 3.2, -1.2, 1.2,
   "Abs[Tan[x+I*y]]",
   "tan z=sin z/cos z"),
  ("3D |cosh z|", S, -1.6, 1.6, -3.2, 3.2,
   "Abs[Cosh[x+I*y]]",
   "cosh z=cos(iz)"),
  ("2D Hohenkarte", C, -3.14, 3.14, 0, 4,
   "Abs[Sin[x+I*0.6]]",
   "sin^2 x+sinh^2 y=R^2"),
]),
("04_gamma.bmf", "IV", "GAMMA DIGAMMA BETA",
 "Gamma, Reciprocal Gamma, Digamma and Euler Beta", [
  ("3D |Gamma|", S, -4, 4, -3, 3,
   "Abs[Gamma[x+I*y]]",
   "Gamma(z)=integral t^(z-1) e^(-t) dt"),
  ("3D |1/Gamma|", S, -4, 4, -3, 3,
   "Abs[1/Gamma[x+I*y]]",
   "1/Gamma(z)=z e^(gamma z) product (1+z/n) e^(-z/n)"),
  ("3D |psi|", S, -3, 5, -3, 3,
   "Abs[Log[Gamma[x+I*y+1]]-Log[Gamma[x+I*y]]]",
   "psi(z+1)=psi(z)+1/z    psi(1)=-gamma"),
  ("3D |Beta|", S, 0.15, 4, 0.15, 4,
   "Abs[Gamma[x]*Gamma[y]/Gamma[x+y]]",
   "B(z,w)=Gamma(z)Gamma(w)/Gamma(z+w)"),
  ("2D Gamma", C, 0.15, 4.5, -4, 8,
   "Gamma[x]",
   "Gamma(1/2)=sqrt(pi)"),
  ("2D 1/Gamma", C, -3.5, 4, 0, 3,
   "Abs[1/Gamma[x+I*0.4]]",
   "|1/Gamma(x+iy)|=const"),
]),
("05_integrals.bmf", "V", "INTEGRAL FUNCTIONS",
 "Ei, li, Si, Ci, Error Function and Fresnel", [
  ("3D |erf|", S, -2.2, 2.2, -2.2, 2.2,
   "Abs[Erf[x+I*y]]",
   "erf(z)=(2/sqrt(pi))*integral_0^z e^(-t^2) dt"),
  ("3D |E1|", S, 0.05, 4, -2, 2,
   "Abs[ExpIntegralE[x+I*y]]",
   "E1(z)=integral_z^inf e^(-t)/t dt"),
  ("2D E1", C, 0.05, 4, 0, 3,
   "ExpIntegralE[x]",
   "li(x)=Ei(ln x)"),
  ("2D Si", C, 0, 16, -0.4, 2,
   "SinIntegral[x]",
   "Si(x)=integral_0^x sin(t)/t dt"),
  ("2D Erf", C, -2.5, 2.5, -1.2, 1.2,
   "Erf[x]",
   "C(u)=integral cos(pi t^2/2) dt"),
]),
("06_riemann_zeta.bmf", "VI", "RIEMANN ZETA (CH. IV)",
 "Riemann Zeta Function: Critical Strip, Pole and Primes", [
  ("3D Strip", S, 0, 1, 0, 36,
   "Abs[Zeta[x+I*y]]",
   "zeta(s)=(1-2^(1-s))^(-1)*sum (-1)^(n-1) n^(-s)"),
  ("3D Pole", S, -4, 2, -12, 12,
   "Abs[Zeta[x+I*y]]",
   "zeta(s)=2^s pi^(s-1) sin(pi s/2) Gamma(1-s) zeta(1-s)"),
  ("2D Spiral", O, 0, 36, -2, 2,
   "Zeta[0.5+I*x]",
   "zeta(1/2+i*gamma_n)=0    gamma_1=14.1347"),
  ("2D Primes", C, 2, 40, 0, 40,
   "x-2*Sqrt[x]*Cos[14.1347*Log[x]]/14.1347",
   "psi(x)=x-sum_rho x^rho/rho-ln(2pi)"),
]),
("07_elliptic_integrals.bmf", "VII", "ELLIPTIC INTEGRALS (CH. V)",
 "Elliptic Integrals F, E, Pi, K", [
  ("3D F(phi,k)", S, 0.05, 0.95, 0.05, 1.5,
   "EllipticF[y,x]",
   "F(phi,k)=integral_0^phi dtheta/sqrt(1-k^2 sin^2 theta)"),
  ("3D Pi", S, 0.05, 0.8, 0.05, 1.4,
   "EllipticF[y,x]/(1-0.3*Sin[y]*Sin[y])",
   "Pi(n;phi,k)=integral dtheta/((1-n sin^2 theta)*sqrt(1-k^2 sin^2 theta))"),
  ("2D K(k)", C, 0, 0.98, 1, 6,
   "EllipticK[x]",
   "K(k)=pi/(2 AGM(1,k'))"),
  ("2D F family", C, 0, 1.57, 0, 4,
   "EllipticF[x,0.6]",
   "k=sin alpha    E(phi,0)=phi"),
]),
("08_elliptic_functions.bmf", "VIII", "ELLIPTIC FUNCTIONS (CH. VI)",
 "Jacobi sn, Weierstrass, Theta and Dedekind eta", [
  ("3D |sn|", S, -4, 4, 0.05, 0.95,
   "Abs[JacobiSN[x,y]]",
   "sn(u+4K)=sn(u)"),
  ("3D |wp|", S, 0.15, 1.8, 0.15, 1.8,
   "1/Abs[Sin[Pi*x]*Sin[Pi*y]]",
   "(wp')^2=4 wp^3-g2 wp-g3"),
  ("3D |theta3|", S, -3.14, 3.14, 0.05, 0.85,
   "Abs[1+2*Exp[-Pi*y]*Cos[2*x]]",
   "theta3(z,q)=1+2 sum q^(n^2) cos(2 n z)"),
  ("3D |eta|", S, -0.5, 0.5, 0.08, 1.4,
   "Exp[-Pi*y/12]*Abs[1-Exp[2*Pi*I*(x+I*y)]]",
   "eta(tau)=q^(1/24) product (1-q^n)"),
  ("2D sn", C, -6, 6, -1.2, 1.2,
   "JacobiSN[x,0.7]",
   "sn^2+cn^2=1"),
  ("2D theta", C, -3.14, 3.14, -1.5, 2.5,
   "1+2*Exp[-1]*Cos[2*x]",
   "theta3^4=theta2^4+theta4^4"),
]),
("09_orthogonal.bmf", "IX", "ORTHOGONAL POLYNOMIALS (CH. VII)",
 "Chebyshev, Laguerre and Hermite", [
  ("3D |T6|", S, -1.4, 1.4, -1.4, 1.4,
   "Abs[ChebyshevT[6,x+I*y]]",
   "T_n(z)=cos(n arccos z)"),
  ("3D Hermite", S, -3, 3, -3, 3,
   "HermiteH[2,x]*HermiteH[1,y]*Exp[-(x*x+y*y)/2]",
   "psi ~ H_m(x) H_n(y) e^(-(x^2+y^2)/2)"),
  ("2D Chebyshev", C, -1, 1, -1.2, 1.2,
   "ChebyshevT[6,x]",
   "T_n(x)=cos(n arccos x)"),
  ("2D Laguerre", C, 0, 8, -1.5, 1.5,
   "Exp[-x/2]*LaguerreL[4,x]",
   "(k+1) L_(k+1)=(2k+1-x) L_k-k L_(k-1)"),
  ("2D Hermite", C, -3, 3, -1.5, 1.5,
   "Exp[-x*x/2]*HermiteH[3,x]",
   "phi_n=(2^n n! sqrt(pi))^(-1/2) e^(-x^2/2) H_n(x)"),
]),
("10_spherical.bmf", "X", "SPHERICAL AND LEGENDRE (CH. VIII)",
 "Spherical Harmonics and Legendre Functions", [
  ("3D Y32", S, 0, 6.2832, 0.05, 3.09,
   "Abs[Sin[y]*Sin[y]*Cos[y]*Cos[2*x]]",
   "Y_3^2 ~ sin^2 theta cos theta cos(2 phi)"),
  ("3D Y42", S, 0, 6.2832, 0.05, 3.09,
   "Abs[Sin[y]*Sin[y]*(7*Cos[y]*Cos[y]-1)*Cos[2*x]]",
   "Y_4^2 ~ sin^2 theta (7 cos^2 theta-1) cos(2 phi)"),
  ("3D Y64", S, 0, 6.2832, 0.05, 3.09,
   "Abs[Sin[y]^4*(11*Cos[y]*Cos[y]-1)*Cos[4*x]]",
   "Y_6^4 ~ sin^4 theta (11 cos^2 theta-1) cos(4 phi)"),
  ("3D Y20", S, 0, 6.2832, 0.05, 3.09,
   "Abs[3*Cos[y]*Cos[y]-1]",
   "Y_2^0 ~ 3 cos^2 theta-1"),
  ("2D Legendre P", C, -1, 1, -1.2, 1.2,
   "LegendreP[5,x]",
   "P_n(x) orthogonal on [-1,1]"),
  ("2D Legendre Q", C, -0.9, 0.9, -2, 2,
   "0.5*Log[(1+x)/(1-x)]",
   "Q_0(x)=(1/2) ln((1+x)/(1-x))"),
]),
("11_bessel.bmf", "XI", "BESSEL KELVIN STRUVE (CH. IX)",
 "Bessel, Airy, Modified Bessel and Kelvin", [
  ("3D Wavefield", S, -8, 8, 0, 6.2832,
   "BesselJ[2,Sqrt[x*x]]*Cos[2*y]",
   "x^2 y''+x y'+(x^2-m^2) y=0"),
  ("3D |J0|", S, -8, 8, -2.2, 2.2,
   "Abs[BesselJ[0,x+I*y]]",
   "J0(z)=sum (-1)^k (z/2)^(2k)/(k!)^2"),
  ("3D |Ai|", S, -6, 4, -2, 2,
   "Abs[AiryAi[x+I*y]]",
   "Ai''(z)-z Ai(z)=0"),
  ("2D J0", C, 0, 16, -0.6, 1.1,
   "BesselJ[0,x]",
   "J0(x)~sqrt(2/(pi x)) cos(x-pi/4)"),
  ("2D I0", C, 0, 3.5, 0, 6,
   "BesselJ[0,I*x]",
   "I0(x)=J0(i x)"),
  ("2D Airy", C, -8, 3, -0.6, 0.8,
   "AiryAi[x]",
   "Ai(0)=0.355028"),
]),
("12_mathieu.bmf", "XII", "MATHIEU FUNCTIONS (CH. X)",
 "Mathieu ce, se and the Ince-Strutt Chart", [
  ("3D Elliptic", S, -3.14, 3.14, -1.2, 1.2,
   "Cos[x]+0.15*y*Cos[3*x]",
   "y''+(a-2 q cos 2z) y=0"),
  ("3D Stability", S, 0, 4, 0, 6,
   "Abs[Cos[y]-2*x]",
   "mu=(1/pi) arccosh(|Tr M|/2)"),
  ("2D Chart", C, 0, 5, -2, 8,
   "1+x-x*x/8",
   "a1(q)=1+q-q^2/8"),
  ("2D ce", C, -3.14, 3.14, -1.4, 1.4,
   "Cos[2*x]+0.2*Cos[4*x]",
   "ce_2n=sum A cos(2 r z)"),
]),
("13_confluent.bmf", "XIII", "CONFLUENT AND WHITTAKER (CH. XI)",
 "Kummer M(a,c;z) and Whittaker", [
  ("3D |M|", S, -2, 2, -2, 2,
   "Abs[Hypergeometric1F1[0.5,1.5,x+I*y]]",
   "M(a,c;z)=sum (a)_k z^k/((c)_k k!)"),
  ("3D Whittaker", S, 0.05, 3, -2, 2,
   "Abs[Exp[-(x+I*y)/2]*Sqrt[x+I*y]*Hypergeometric1F1[0.5,2,x+I*y]]",
   "M_(k,mu)(z)=e^(-z/2) z^(mu+1/2) M(mu-k+1/2,2 mu+1;z)"),
  ("2D Kummer", C, -1, 3, 0, 8,
   "Hypergeometric1F1[1,1,x]",
   "M(1,1;x)=e^x    M(-n,1;x)=L_n(x)"),
  ("2D Hydrogen", C, 0, 12, 0, 0.6,
   "x*x*Exp[-x]",
   "R_10(r)~e^(-r)"),
]),
("14_physics.bmf", "XIV", "PHYSICS FUNCTIONS (CH. XII)",
 "Planck, Langevin, Debye and the Heat Kernel", [
  ("3D Planck", S, 0.15, 4, 0.4, 3,
   "1/(y*y*y*y*y*(Exp[1/(x*y)]-1))",
   "B(lambda,T)=(2 h c^2/lambda^5)/(e^(hc/(lambda k T))-1)"),
  ("3D Heat", S, -3, 3, 0.05, 1.4,
   "Exp[-x*x/(4*y)]/Sqrt[4*Pi*y]",
   "G(x,t)=(4 pi D t)^(-1/2) exp(-x^2/(4 D t))"),
  ("2D Planck", C, 0.15, 6, 0, 2,
   "1/(x^5*(Exp[1/x]-1))",
   "lambda_max*T=2.8978e-3"),
  ("2D Langevin", C, 0.15, 6, 0, 1.1,
   "Coth[x]-1/x",
   "L(x)=coth x-1/x"),
  ("2D Debye", C, 0.2, 4, 0, 1.1,
   "1-Exp[-1/x]",
   "D3(x)=(3/x^3)*integral t^4 e^t/(e^t-1)^2 dt"),
  ("2D Heat", C, -3, 3, 0, 1.4,
   "Exp[-x*x]/Sqrt[Pi]",
   "sigma(t)=sqrt(2 D t)"),
]),
("15_taylor.bmf", "XV", "TAYLOR LAURENT LOG",
 "Taylor, Laurent, exp(1/z) and Log", [
  ("3D Taylor", S, -1.6, 1.6, -1.6, 1.6,
   "Abs[1/(1+(x+I*y)*(x+I*y))]",
   "S_N(z)=sum (-1)^n z^(2n)    |z|<1"),
  ("3D Laurent", S, -2, 2, -2, 2,
   "Abs[1/(x+I*y-0.6)-2/(x+I*y+0.8)]",
   "contour integral=2 pi i * sum residues"),
  ("3D exp(1/z)", S, -1.2, 1.2, -1.2, 1.2,
   "Abs[Exp[1/(x+I*y)]]",
   "e^(1/z)=sum 1/(n! z^n)"),
  ("3D Log", S, -2, 2, -2, 2,
   "Arg[x+I*y]",
   "log(r e^(i theta))=ln r+i(theta+2 pi k)"),
  ("2D Taylor", C, -1.6, 1.6, -1, 2,
   "1/(1+x*x)",
   "1/(1+x^2)=sum (-1)^n x^(2n)"),
  ("2D Cauchy", C, 0, 6.2832, -2, 2,
   "Cos[x]/(Cos[x]-0.4)",
   "contour integral=2 pi i * sum residues inside"),
]),
("16_conformal.bmf", "XVI", "CONFORMAL AND RIEMANN SPHERE",
 "Joukowski, Blaschke and the Riemann Sphere", [
  ("3D Joukowski", S, -2, 2, -2, 2,
   "Abs[(x+I*y)+0.25/(x+I*y)]",
   "w(z)=z+a^2/z"),
  ("3D Blaschke", S, -1.6, 1.6, -1.6, 1.6,
   "Abs[((x+I*y)-0.4)/((1-0.4*(x-I*y)))]",
   "B(z)=product (z-a)/(1-conj(a) z)"),
  ("3D Sphere", S, -2, 2, -2, 2,
   "Abs[((x+I*y)^3-1)/((x+I*y)^3+1)]",
   "C-hat=C union {infinity} ~ S^2"),
  ("2D Joukowski", C, 0, 6.2832, -2, 2,
   "Cos[x]+0.5*Cos[x]",
   "w(z)=z+1/z"),
]),
("17_logarithms.bmf", "XVII", "LOGARITHMS LAMBERT SQRT",
 "Complex Log, Polylog, Lambert W and sqrt(z)", [
  ("3D ln", S, -2, 2, -2, 2,
   "Arg[x+I*y]",
   "ln(r e^(i theta))=ln r+i(theta+2 pi k)"),
  ("3D q-Log", S, 0.05, 2.5, -2, 2,
   "Abs[((x+I*y)^(1-1.4)-1)/(1-1.4)]",
   "ln_q(z)=(z^(1-q)-1)/(1-q)"),
  ("3D Polylog", S, -0.9, 0.9, -0.9, 0.9,
   "Abs[Zeta[2]*(x+I*y)]",
   "Li_s(z)=sum z^n/n^s    Li_s(1)=zeta(s)"),
  ("3D Lambert", S, -0.3, 2, -2, 2,
   "Abs[Log[1+(x+I*y)]]",
   "W(z) e^W(z)=z    branch z=-1/e"),
  ("3D sqrt", S, -2, 2, -2, 2,
   "Arg[Sqrt[x+I*y]]",
   "sqrt(r e^(i theta))=sqrt(r) e^(i theta/2)"),
  ("2D Lambert", C, -0.3, 2, -1.2, 1.2,
   "Log[1+x]",
   "W0(-1/e)=W-1(-1/e)=-1"),
]),
("18_minimal.bmf", "XVIII", "3D MINIMAL SURFACES",
 "Enneper, Klein Bottle and Catenoid-Helicoid", [
  ("3D Enneper", S, -1.5, 1.5, -1.5, 1.5,
   "x*x-y*y",
   "x=u-u^3/3+u v^2    y=v-v^3/3+v u^2    z=u^2-v^2"),
  ("3D Klein", S, 0, 6.2832, 0, 6.2832,
   "Sin[x]*Cos[y/2]",
   "figure-8 Klein bottle, chi=0"),
  ("3D Bonnet", S, -2, 2, 0, 6.2832,
   "Cosh[x]*Cos[y]",
   "X(alpha)=cos alpha * catenoid+sin alpha * helicoid"),
]),
("19_calabi_yau.bmf", "XIX", "3D CALABI-YAU SPACES",
 "Quintic, K3, Sextic, Dwork Conifold and Cubic", [
  ("3D Quintic", S, 0, 6.2832, 0, 6.2832,
   "Cos[5*x]+Cos[5*y]",
   "z1^5+z2^5=1    chi=-200"),
  ("3D K3", S, 0, 6.2832, 0, 6.2832,
   "Cos[4*x]+Cos[4*y]",
   "z1^4+z2^4=1    chi=24"),
  ("3D Sextic", S, 0, 6.2832, 0, 6.2832,
   "Cos[6*x]+Cos[6*y]",
   "z1^6+z2^6=1    chi=-204"),
  ("3D Conifold", S, 0, 6.2832, 0, 6.2832,
   "Cos[5*x]+Cos[5*y]-Cos[x+y]",
   "z1^5+z2^5-5 psi z1 z2=1"),
  ("3D Cubic", S, 0, 6.2832, 0, 6.2832,
   "Cos[3*x]+Cos[3*y]",
   "z1^3+z2^3=1    chi=0"),
]),
("20_yang_mills.bmf", "XX", "3D YANG-MILLS AND HOPF",
 "BPST Instanton and the Hopf Fibration", [
  ("3D BPST", S, -2, 2, -2, 2,
   "48*0.1296/((x*x+y*y+0.36)*(x*x+y*y+0.36))^2",
   "Tr(F F)=48 rho^4/(r^2+rho^2)^4"),
  ("3D Hopf", S, 0, 6.2832, 0, 6.2832,
   "Sin[x]*Sin[y]",
   "S^1 -> SU(2)~S^3 -> S^2    linking=1"),
]),
("21_lie.bmf", "XXI", "3D LIE MANIFOLDS",
 "Dupin Cyclide and the Trefoil in SU(2)", [
  ("3D Dupin", S, 0, 6.2832, 0, 6.2832,
   "(2+Cos[y])*Cos[x]",
   "Dupin cyclide, inversion of a torus"),
  ("3D Trefoil", S, 0, 6.2832, 0, 6.2832,
   "Sin[2*x]*Cos[3*y]",
   "z1^2+z2^3=0 intersect S^3"),
]),
]


def c_escape(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def c_float(v):
    return "%.8f" % float(v) + "f"


def main():
    os.makedirs(LIB, exist_ok=True)
    lines = []
    lines.append("/* Generated by src/apps/notebook/gen_catalog.py. */")
    lines.append('#include "notebook_int.h"')
    lines.append("")
    lines.append("const int nb_station_count = %d;" % len(STATIONS))
    lines.append("const int nb_riemann_index = 5;")
    lines.append("")
    lines.append("const NbStation nb_stations[%d] = {" % len(STATIONS))
    for idx, (fn, roman, disc, title, parts) in enumerate(STATIONS):
        assert 1 <= len(parts) <= 6
        for tag, kind, x0, x1, y0, y1, expr, formula in parts:
            assert len(tag) < 64, tag
            assert len(expr) < 160, expr
            assert len(formula) < 160, formula
        body = []
        body.append("(* @ID %d *)" % (idx + 1))
        body.append("(* @TITLE %s *)" % title)
        body.append("(* @SUBTITLE %s  %s *)" % (roman, disc))
        body.append("(* @CATEGORY SPECIAL FUNCTIONS *)")
        body.append("(* @PARTS %d *)" % len(parts))
        for i, (tag, kind, x0, x1, y0, y1, expr, formula) in enumerate(parts, 1):
            body.append("(* @PART %d %s *)" % (i, tag))
        body.append("(* @FORMULA %s *)" % parts[0][7])
        body.append("(* Source: edu/math-engine.js station %s, drawn with edu/math-special.js. *)" % roman)
        for i, (tag, kind, x0, x1, y0, y1, expr, formula) in enumerate(parts, 1):
            head = {S: "Plot3D", C: "Plot", O: "ParametricPlot"}[kind]
            body.append("")
            body.append("(* @PART %d %s *)" % (i, tag))
            body.append("(* %s *)" % formula)
            if kind == S:
                body.append("%s[%s, {x, %g, %g}, {y, %g, %g}]" % (head, expr, x0, x1, y0, y1))
            elif kind == O:
                body.append("%s[{Re[%s], Im[%s]}, {x, %g, %g}]" % (head, expr, expr, x0, x1))
            else:
                body.append("%s[%s, {x, %g, %g}]" % (head, expr, x0, x1))
        path = os.path.join(LIB, fn)
        with open(path, "w", encoding="utf-8") as f:
            f.write("\n".join(body) + "\n")
        lines.append("  {")
        lines.append("    %s, %s, %s, %s, %d, {" % (
            c_escape(fn), c_escape(roman), c_escape(disc), c_escape(title), len(parts)))
        for tag, kind, x0, x1, y0, y1, expr, formula in parts:
            k = {"S": "NB_SURFACE", "C": "NB_CURVE", "O": "NB_ORBIT"}[kind]
            lines.append("      { %s, %s, %s, %s, %s, %s, %s, %s }," % (
                c_escape(tag), c_escape(formula), c_escape(expr), k,
                c_float(x0), c_float(x1), c_float(y0), c_float(y1)))
        lines.append("    },")
        lines.append("  },")
    lines.append("};")
    lines.append("")
    with open(CAT, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    print("stations", len(STATIONS), "parts", sum(len(s[4]) for s in STATIONS))


if __name__ == "__main__":
    main()
