// pd_msm_host.h, force-included, declares the rest. the provider ops are as the kernel's
// linux/pd_providers.h has them, for the soc clock providers
#ifndef PD_MSM_HOST_PD_PROVIDERS_H
#define PD_MSM_HOST_PD_PROVIDERS_H

struct pd_clk_ops {
    void            *(*xlate)(void *priv, const struct of_phandle_args *spec);
    int             (*enable)(void *hw);
    void            (*disable)(void *hw);
    int             (*set_rate)(void *hw, unsigned long rate);
    unsigned long   (*get_rate)(void *hw);
    long            (*round_rate)(void *hw, unsigned long rate);
};

struct pd_power_ops {
    void    *(*xlate)(void *priv, const struct of_phandle_args *spec);
    int     (*power_on)(void *hw);
    int     (*power_off)(void *hw);
};

int pd_clk_provider_add(const char *compatible, const struct pd_clk_ops *ops, void *priv);
int pd_power_provider_add(const char *compatible, const struct pd_power_ops *ops, void *priv);

#endif
