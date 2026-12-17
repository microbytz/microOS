! ftest.f90 -- Fortran kernels linked into FTEST.ELF (Gemini OS).
!
! Pipeline: gfortran -m32 -c emits a COFF i386 object that links through
! the same ld -mi386pe tail as gcc -m32 output. ftest.c (same basename)
! provides main()/stdio and calls these subroutines.
!
! Conventions that matter:
!  * SUBROUTINES ONLY -- a `program` unit would emit its own _main and
!    collide with the C driver's. Keep this file kernel-only.
!  * gfortran passes every dummy argument BY REFERENCE and appends a
!    trailing underscore on i386pe: subroutine ft_fib -> symbol _ft_fib_.
!    The C side declares `extern void ft_fib_(int*, int*)`.
!  * INTEGER-ONLY kernels: no intrinsics, no I/O, no ALLOCATABLE -- those
!    pull in libgfortran/libm symbols we do not ship (there is no 32-bit
!    libgfortran on the host). A real(8) dot product is fine: x87 ops are
!    inline, no libcall.

subroutine ft_fib(n, r)
  integer, intent(in) :: n
  integer, intent(out) :: r
  integer :: i, a, b, t
  a = 0
  b = 1
  do i = 1, n
    t = a + b
    a = b
    b = t
  end do
  r = a
end subroutine ft_fib

subroutine ft_gcd(a, b, g)
  integer, intent(inout) :: a, b
  integer, intent(out) :: g
  integer :: t
  a = abs(a)
  b = abs(b)
  do while (b /= 0)
    t = mod(a, b)
    a = b
    b = t
  end do
  g = a
end subroutine ft_gcd

subroutine ft_primes(n, cnt)
  integer, intent(in) :: n
  integer, intent(out) :: cnt
  integer :: i, j
  logical :: isp
  cnt = 0
  do i = 2, n
    isp = .true.
    j = 2
    do while (j*j <= i)
      if (mod(i, j) == 0) then
        isp = .false.
        exit
      end if
      j = j + 1
    end do
    if (isp) cnt = cnt + 1
  end do
end subroutine ft_primes

subroutine ft_dot(n, a, b, d)
  integer, intent(in) :: n
  integer, intent(in) :: a(*), b(*)
  integer, intent(out) :: d
  integer :: i, s
  s = 0
  do i = 1, n
    s = s + a(i)*b(i)
  end do
  d = s
end subroutine ft_dot

subroutine ft_ddot(n, a, b, d)
  integer, intent(in) :: n
  real(8), intent(in) :: a(*), b(*)
  real(8), intent(out) :: d
  integer :: i
  real(8) :: s
  s = 0.0d0
  do i = 1, n
    s = s + a(i)*b(i)
  end do
  d = s
end subroutine ft_ddot

subroutine ft_sort(n, a)
  integer, intent(in) :: n
  integer, intent(inout) :: a(*)
  integer :: i, j, t
  do i = 1, n-1
    do j = 1, n-i
      if (a(j) > a(j+1)) then
        t = a(j)
        a(j) = a(j+1)
        a(j+1) = t
      end if
    end do
  end do
end subroutine ft_sort
