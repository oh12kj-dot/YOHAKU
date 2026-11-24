"""Explicit reviewed recipe dispatch; never guess a cabinet from an arbitrary URL."""
def reconstruct(job, profile, out, status):
    import porto_reconstruction, avboard_reconstruction
    variant=next(v for v in job['source']['variants'] if v['id']==job['variantId'])
    for recipe in [porto_reconstruction,avboard_reconstruction]:
        if recipe.supports(job['source'],variant):
            return recipe.reconstruct(job,profile,out,status)
    raise ValueError('No reviewed structural recipe matches this product and variant')
