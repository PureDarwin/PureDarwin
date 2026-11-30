#include "../include/openlibm_fenv_arm.h"

const fenv_t _FE_DFL_ENV = {0};

static const uint64_t exception_mask = FE_ALL_EXCEPT;
static const uint64_t trap_enable_mask = 0x9f00;

int
fegetenv(fenv_t *envp)
{
    __asm__ volatile("mrs %0, fpsr" : "=r"(envp->__fpsr));
    __asm__ volatile("mrs %0, fpcr" : "=r"(envp->__fpcr));
    return 0;
}

int
fesetenv(const fenv_t *envp)
{
    __asm__ volatile("msr fpsr, %0" : : "r"(envp->__fpsr) : "memory");
    __asm__ volatile("msr fpcr, %0" : : "r"(envp->__fpcr) : "memory");
    return 0;
}

int
feholdexcept(fenv_t *envp)
{
    fegetenv(envp);
    fenv_t held = {
        .__fpsr = envp->__fpsr & ~exception_mask,
        .__fpcr = envp->__fpcr & ~trap_enable_mask,
    };
    return fesetenv(&held);
}

int
fetestexcept(int excepts)
{
    uint64_t status;
    __asm__ volatile("mrs %0, fpsr" : "=r"(status));
    return (int)(status & (uint32_t)excepts & exception_mask);
}

int
feclearexcept(int excepts)
{
    uint64_t status;
    __asm__ volatile("mrs %0, fpsr" : "=r"(status));
    status &= ~((uint32_t)excepts & exception_mask);
    __asm__ volatile("msr fpsr, %0" : : "r"(status));
    return 0;
}

int
feraiseexcept(int excepts)
{
    uint64_t status;
    __asm__ volatile("mrs %0, fpsr" : "=r"(status));
    status |= (uint32_t)excepts & exception_mask;
    __asm__ volatile("msr fpsr, %0" : : "r"(status));
    return 0;
}

int
fegetexceptflag(fexcept_t *flagp, int excepts)
{
    *flagp = (fexcept_t)fetestexcept(excepts);
    return 0;
}

int
fesetexceptflag(const fexcept_t *flagp, int excepts)
{
    uint64_t status;
    const uint64_t mask = (uint32_t)excepts & exception_mask;
    __asm__ volatile("mrs %0, fpsr" : "=r"(status));
    status = (status & ~mask) | (*flagp & mask);
    __asm__ volatile("msr fpsr, %0" : : "r"(status));
    return 0;
}

int
fesetround(int mode)
{
    const uint64_t round_mask = FE_TOWARDZERO;
    if ((uint64_t)mode & ~round_mask)
        return -1;
    uint64_t control;
    __asm__ volatile("mrs %0, fpcr" : "=r"(control));
    control = (control & ~round_mask) | (uint64_t)mode;
    __asm__ volatile("msr fpcr, %0" : : "r"(control) : "memory");
    return 0;
}

int
feupdateenv(const fenv_t *envp)
{
    const int raised = fetestexcept(FE_ALL_EXCEPT);
    fesetenv(envp);
    return feraiseexcept(raised);
}

double
nanl(const char *tagp)
{
    (void)tagp;
    return __builtin_nan("");
}

long double
frexpl(long double value, int *exponent)
{
    return __builtin_frexp((double)value, exponent);
}
