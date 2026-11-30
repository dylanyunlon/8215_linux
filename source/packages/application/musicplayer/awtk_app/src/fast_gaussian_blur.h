// Copyright (C) 2017-2022 Basile Fraboni
// Copyright (C) 2014 Ivan Kutskir (for the original fast blur implementation)
// All Rights Reserved
// You may use, distribute and modify this code under the
// terms of the MIT license. For further details please refer 
// to : https://mit-license.org/
//
#pragma once

#include <cstdint>
#include <cstdlib>
#include <cmath>
#include <cstdio>
#include <algorithm>
#include <type_traits>


enum Border
{
    kExtend,
    kKernelCrop,
    kMirror,
    kWrap,
};

template<Border P>
inline int remap_index(const int begin, const int end, const int index)
{
    const bool inside = index >= begin && index < end;
    if (!inside)
    {
        if (P == kWrap)
        {
            const int length = end-begin;
            const int repeat = std::abs(index / length)+1;
            const int value = index + repeat * length;
            return begin+(value%length);
        }
        else if (P == kMirror)
        {
            const int length = end-begin, last = end-1, slength = length-1;
            const int pindex = index < begin ? last-index+slength : index-begin;
            const int repeat = pindex / slength;
            const int mod = pindex % slength;
            return repeat%2 ? slength-mod+begin : mod+begin;
        }
        else if (P == kExtend)
        {
            return std::min(end-1, std::max(begin, index));
        }
    }
    return index;
};

enum Kernel
{
    kSmall,
    kMid,
    kLarge,
};

template<typename T>
constexpr float round_v() { return std::is_integral<T>::value ? 0.5f : 0.f; }

template<typename T, int C, Kernel kernel = kSmall>
inline void horizontal_blur_extend(const T * in, T * out, const int w, const int h, const int r)
{
    using calc_type = std::conditional_t<std::is_integral<T>::value, int, float>;

    const float iarr = 1.f / (r+r+1);
    
    for(int i=0; i<h; i++) 
    {
        const int begin = i*w;
        const int end = begin+w;
        calc_type fv[C], lv[C], acc[C];

        for(int ch=0; ch<C; ++ch)
        {
            fv[ch] =  in[begin*C+ch];
            lv[ch] =  in[(end-1)*C+ch];
            acc[ch] = (r+1)*fv[ch];
        }

        if(kernel == kLarge)
        {
            for(int j=0; j<r; j++)
            for(int ch=0; ch<C; ++ch)
            {
                acc[ch] += j < w ? in[(begin+j)*C+ch] : lv[ch];
            }

            for(int ti = begin; ti < end; ti++)
            for(int ch=0; ch<C; ++ch)
            {
                acc[ch] += lv[ch] - fv[ch];
                out[ti*C+ch] = acc[ch]*iarr + round_v<T>();
            }
        }
        else if(kernel == kMid)
        {
            int ti = begin, li = begin-r-1, ri = begin+r;

            for(int j=ti; j<ri; j++)
            for(int ch=0; ch<C; ++ch)
            {
                acc[ch] += in[j*C+ch];
            }

            for(; ri<end; ri++, ti++, li++)
            for(int ch=0; ch<C; ++ch)
            {
                acc[ch] += in[ri*C+ch] - fv[ch];
                out[ti*C+ch] = acc[ch]*iarr + round_v<T>();
            }

            for(; li<begin; ti++, li++)
            for(int ch=0; ch<C; ++ch)
            {
                acc[ch] += lv[ch] - fv[ch];
                out[ti*C+ch] = acc[ch]*iarr + round_v<T>();
            }

            for(; ti<end; ti++, li++)
            for(int ch=0; ch<C; ++ch)
            {
                acc[ch] += lv[ch] - in[li*C+ch];
                out[ti*C+ch] = acc[ch]*iarr + round_v<T>();
            }
        }
        else if(kernel == kSmall)
        {
            int ti = begin, li = begin-r-1, ri = begin+r;

            for(int j=ti; j<ri; j++)
            for(int ch=0; ch<C; ++ch)
            {
                acc[ch] += in[j*C+ch];
            }

            for(; li<begin; ri++, ti++, li++)
            for(int ch=0; ch<C; ++ch)
            {
                acc[ch] += in[ri*C+ch] - fv[ch];
                out[ti*C+ch] = acc[ch]*iarr + round_v<T>();
            }

            for(; ri<end; ri++, ti++, li++)
            for(int ch=0; ch<C; ++ch)
            {
                acc[ch] += in[ri*C+ch] - in[li*C+ch];
                out[ti*C+ch] = acc[ch]*iarr + round_v<T>();
            }

            for(; ti<end; ti++, li++)
            for(int ch=0; ch<C; ++ch)
            {
                acc[ch] += lv[ch] - in[li*C+ch];
                out[ti*C+ch] = acc[ch]*iarr + round_v<T>();
            }
        }
    }
}

template<typename T, int C, Kernel kernel = kSmall>
inline void horizontal_blur_kernel_crop(const T * in, T * out, const int w, const int h, const int r)
{
    using calc_type = std::conditional_t<std::is_integral<T>::value, int, float>;

    const float iarr = 1.f / (r+r+1);
    const float iwidth = 1.f / w;
    
    for(int i=0; i<h; i++)
    {
        const int begin = i*w;
        const int end = begin+w;
        calc_type acc[C] = { 0 };

        if(kernel == kLarge)
        {
            for(int j=begin; j<end; j++)
            for(int ch=0; ch < C; ++ch)
            {
                acc[ch] += in[j*C+ch];
            }

            for(int j=begin; j<end; j++)
            for(int ch=0; ch < C; ++ch)
            {
                out[j*C+ch] = acc[ch]*iwidth + round_v<T>();
            }
        }
        else if(kernel == kMid)
        {
            int ti = begin, li = begin-r-1, ri = begin+r;   
            
            for(int j=ti; j<ri; j++)
            for(int ch=0; ch<C; ++ch)
            {
                acc[ch] += in[j*C+ch];
            }

            for(; ri<end; ri++, ti++, li++)
            for(int ch=0; ch<C; ++ch)
            { 
                acc[ch] += in[ri*C+ch];
                const float inorm = 1.f / float(ri+1-begin);
                out[ti*C+ch] = acc[ch]*inorm + round_v<T>();
            }

            for(; li<begin; ti++, li++)
            for(int ch=0; ch<C; ++ch)
            { 
                out[ti*C+ch] = acc[ch]*iwidth + round_v<T>();
            }

            for(; ti<end; ti++, li++)
            for(int ch=0; ch<C; ++ch)
            { 
                acc[ch] -= in[li*C+ch];
                const float inorm = 1.f / float(end-li-1);
                out[ti*C+ch] = acc[ch]*inorm + round_v<T>();
            }
        }
        else if(kernel == kSmall)
        {
            int ti = begin, li = begin-r-1, ri = begin+r;

            for(int j=ti; j<ri; j++)
            for(int ch=0; ch<C; ++ch)
            {
                acc[ch] += in[j*C+ch];
            }

            for(; li<begin; ri++, ti++, li++)
            for(int ch=0; ch<C; ++ch)
            { 
                acc[ch] += in[ri*C+ch];
                const float inorm = 1.f / float(ri+1-begin);
                out[ti*C+ch] = acc[ch]*inorm + round_v<T>();
            }

            for(; ri<end; ri++, ti++, li++)
            for(int ch=0; ch<C; ++ch)
            { 
                acc[ch] += in[ri*C+ch] - in[li*C+ch];
                out[ti*C+ch] = acc[ch]*iarr + round_v<T>();
            }

            for(; ti<end; ti++, li++)
            for(int ch=0; ch<C; ++ch)
            { 
                acc[ch] -= in[li*C+ch];
                const float inorm = 1.f / float(end-li-1);
                out[ti*C+ch] = acc[ch]*inorm + round_v<T>();
            }
        }
    }
}

template<typename T, int C, Kernel kernel = kSmall>
inline void horizontal_blur_mirror(const T* in, T* out, const int w, const int h, const int r)
{
    using calc_type = std::conditional_t<std::is_integral<T>::value, int, float>;

    const double iarr = 1.f/(r+r+1);
    
    for (int i = 0; i < h; i++)
    {
        const int begin = i*w;
        const int end = begin+w;
        calc_type acc[C] = { 0 };

        int ti = begin, li = begin-r-1, ri = begin+r;

        if(kernel == kLarge)
        {
            for(int j=li; j<ri; j++) 
            for(int ch=0; ch<C; ++ch)
            {
                const int id = remap_index<kMirror>(begin, end, j);
                acc[ch] += in[id*C+ch];
            }

            for(int j=0; j<w; j++, ri++, ti++, li++) 
            for(int ch=0; ch<C; ++ch)
            { 
                const int rid = remap_index<kMirror>(begin, end, ri);
                const int lid = remap_index<kMirror>(begin, end, li);
                acc[ch] += in[rid*C+ch] - in[lid*C+ch];
                out[ti*C+ch] = acc[ch]*iarr + round_v<T>();
            }
        }
        else if(kernel == kMid)
        {
            for(int j=li; j<begin; j++) 
            for(int ch=0; ch<C; ++ch)
            {
                const int lid = 2 * begin - j;
                acc[ch] += in[lid*C+ch];
            }

            for(int j=begin; j<ri; j++) 
            for(int ch=0; ch<C; ++ch)
            {
                acc[ch] += in[j*C+ch];
            }

            for(; ri<end; ri++, ti++, li++)
            for(int ch=0; ch<C; ++ch)
            { 
                const int lid = 2 * begin - li;
                acc[ch] += in[ri*C+ch] - in[lid*C+ch];
                out[ti*C+ch] = acc[ch]*iarr + round_v<T>();
            }

            for(; li<begin; ri++, ti++, li++)
            for(int ch=0; ch<C; ++ch)
            { 
                const int rid = 2 * end - 2 - ri;
                const int lid = 2 * begin - li;
                acc[ch] += in[rid*C+ch] - in[lid*C+ch];
                out[ti*C+ch] = acc[ch]*iarr + round_v<T>();
            }

            for(; ti<end; ri++, ti++, li++)
            for(int ch=0; ch<C; ++ch)
            {
                const int rid = 2*end-2-ri;
                acc[ch] += in[rid*C+ch] - in[li*C+ch];
                out[ti*C+ch] = acc[ch]*iarr + round_v<T>();
            }
        }
        else if(kernel == kSmall)
        {
            for(int j=li; j<begin; j++) 
            for(int ch=0; ch<C; ++ch)
            {
                const int lid = 2 * begin - j;
                acc[ch] += in[lid*C+ch];
            }

            for(int j=begin; j<ri; j++) 
            for(int ch=0; ch<C; ++ch)
            {
                acc[ch] += in[j*C+ch];
            }

            for(; li<begin; ri++, ti++, li++)
            for(int ch=0; ch<C; ++ch)
            { 
                const int lid = 2 * begin - li;
                acc[ch] += in[ri*C+ch] - in[lid*C+ch];
                out[ti*C+ch] = acc[ch]*iarr + round_v<T>();
            }

            for(; ri<end; ri++, ti++, li++) 
            for(int ch=0; ch<C; ++ch)
            { 
                acc[ch] += in[ri*C+ch] - in[li*C+ch];
                out[ti*C+ch] = acc[ch]*iarr + round_v<T>();
            }

            for(; ti<end; ri++, ti++, li++)
            for(int ch=0; ch<C; ++ch)
            {
                const int rid = 2*end-2-ri;
                acc[ch] += in[rid*C+ch] - in[li*C+ch];
                out[ti*C+ch] = acc[ch]*iarr + round_v<T>();
            }
        }
    }
}

template<typename T, int C>
inline void horizontal_blur_wrap(const T* in, T* out, const int w, const int h, const int r)
{
    using calc_type = std::conditional_t<std::is_integral<T>::value, int, float>;

    const float iarr = 1.f / (r+r+1);
    
    for(int i=0; i<h; i++) 
    {
        const int begin = i*w;
        const int end = begin+w;
        int ti = begin, li = begin-r-1, ri = begin+r;
        calc_type acc[C] = { 0 };

        for(int j=li; j<ri; j++) 
        for(int ch=0; ch<C; ++ch)
        {
            const int id = remap_index<kWrap>(begin, end, j);
            acc[ch] += in[id*C+ch];
        }

        for(int j=0; j<w; j++, ri++, ti++, li++) 
        for(int ch=0; ch<C; ++ch)
        {
            const int rid = remap_index<kWrap>(begin, end, ri);
            const int lid = remap_index<kWrap>(begin, end, li);
            acc[ch] += in[rid*C+ch] - in[lid*C+ch];
            out[ti*C+ch] = acc[ch]*iarr + round_v<T>();
        }
    }
}

template<typename T, int C, Border P = kMirror>
inline void horizontal_blur(const T * in, T * out, const int w, const int h, const int r)
{
    if(P == kExtend)
    {
        if( r < w/2 )       horizontal_blur_extend<T,C,Kernel::kSmall>(in, out, w, h, r);
        else if( r < w )    horizontal_blur_extend<T,C,Kernel::kMid  >(in, out, w, h, r);
        else                horizontal_blur_extend<T,C,Kernel::kLarge>(in, out, w, h, r);
    }
    else if(P == kKernelCrop)
    {
        if( r < w/2 )       horizontal_blur_kernel_crop<T,C,Kernel::kSmall>(in, out, w, h, r);
        else if( r < w )    horizontal_blur_kernel_crop<T,C,Kernel::kMid  >(in, out, w, h, r);
        else                horizontal_blur_kernel_crop<T,C,Kernel::kLarge>(in, out, w, h, r);
    }
    else if(P == kMirror)
    {
        if( r < w/2 )       horizontal_blur_mirror<T,C,Kernel::kSmall>(in, out, w, h, r);
        else if( r < w )    horizontal_blur_mirror<T,C,Kernel::kMid  >(in, out, w, h, r);
        else                horizontal_blur_mirror<T,C,Kernel::kLarge>(in, out, w, h, r);
    }
    else if(P == kWrap)
    {
        horizontal_blur_wrap<T,C>(in, out, w, h, r);
    }
}

template<typename T, Border P = kMirror>
inline void horizontal_blur(const T * in, T * out, const int w, const int h, const int c, const int r)
{
    switch(c)
    {
        case 1: horizontal_blur<T,1,P>(in, out, w, h, r); break;
        case 2: horizontal_blur<T,2,P>(in, out, w, h, r); break;
        case 3: horizontal_blur<T,3,P>(in, out, w, h, r); break;
        case 4: horizontal_blur<T,4,P>(in, out, w, h, r); break;
        default: printf("horizontal_blur over %d channels is not supported yet. Add a specific case if possible or fall back to the generic version.\n", c); break;
    }
}

template<typename T, int C>
inline void flip_block(const T * in, T * out, const int w, const int h)
{
    constexpr int block = 256/C;
    
    for(int x= 0; x < w; x+= block)
    for(int y= 0; y < h; y+= block)
    {
        const T * p = in + y*w*C + x*C;
        T * q = out + y*C + x*h*C;
        
        const int blockx= std::min(w, x+block) - x;
        const int blocky= std::min(h, y+block) - y;
        for(int xx= 0; xx < blockx; xx++)
        {
            for(int yy= 0; yy < blocky; yy++)
            {
                for(int k= 0; k < C; k++)
                    q[k]= p[k];
                p+= w*C;
                q+= C;                    
            }
            p+= -blocky*w*C + C;
            q+= -blocky*C + h*C;
        }
    }
}
template<typename T>
inline void flip_block(const T * in, T * out, const int w, const int h, const int c)
{
    switch(c)
    {
        case 1: flip_block<T,1>(in, out, w, h); break;
        case 2: flip_block<T,2>(in, out, w, h); break;
        case 3: flip_block<T,3>(in, out, w, h); break;
        case 4: flip_block<T,4>(in, out, w, h); break;
        default: printf("flip_block over %d channels is not supported yet. Add a specific case if possible or fall back to the generic version.\n", c); break;
    }
}

inline float sigma_to_box_radius(int boxes[], const float sigma, const int n)
{
    float wi = std::sqrt((12*sigma*sigma/n)+1);
    int wl = wi;
    if(wl%2==0) wl--;
    int wu = wl+2;
                
    float mi = (12*sigma*sigma - n*wl*wl - 4*n*wl - 3*n)/(-4*wl - 4);
    int m = mi+0.5f;
                
    for(int i=0; i<n; i++) 
        boxes[i] = ((i < m ? wl : wu) - 1) / 2;

    return std::sqrt((m*wl*wl+(n-m)*wu*wu-n)/12.f);
}

template<typename T, unsigned int N, Border P>
inline void fast_gaussian_blur(T *& in, T *& out, const int w, const int h, const int c, const float sigma) 
{
    int boxes[N];
    sigma_to_box_radius(boxes, sigma, N);

    for(int i = 0; i < N; ++i)
    {
        horizontal_blur<T,P>(in, out, w, h, c, boxes[i]);
        std::swap(in, out);
    }   

    flip_block(in, out, w, h, c);
    std::swap(in, out);
    
    for(int i = 0; i < N; ++i)
    {
        horizontal_blur<T,P>(in, out, h, w, c, boxes[i]);
        std::swap(in, out);
    }   
    
    flip_block(in, out, h, w, c);
}

template<typename T, Border P>
inline void fast_gaussian_blur(T *& in, T *& out, const int w, const int h, const int c, const float sigma) 
{
    int boxes[3];
    sigma_to_box_radius(boxes, sigma, 3);

    horizontal_blur<T,P>(in, out, w, h, c, boxes[0]);
    horizontal_blur<T,P>(out, in, w, h, c, boxes[1]);
    horizontal_blur<T,P>(in, out, w, h, c, boxes[2]);
    
    flip_block(out, in, w, h, c);
    
    horizontal_blur<T,P>(in, out, h, w, c, boxes[0]);
    horizontal_blur<T,P>(out, in, h, w, c, boxes[1]);
    horizontal_blur<T,P>(in, out, h, w, c, boxes[2]);
    
    flip_block(out, in, h, w, c);
    
    std::swap(in, out);    
}

template<typename T, Border P = kMirror>
void fast_gaussian_blur(T *& in, T *& out, const int w, const int h, const int c, const float sigma, const uint32_t n)
{
    switch(n)
    {
        case 1: fast_gaussian_blur<T,1,P>(in, out, w, h, c, sigma); break;
        case 2: fast_gaussian_blur<T,2,P>(in, out, w, h, c, sigma); break;
        case 3: fast_gaussian_blur<T,  P>(in, out, w, h, c, sigma); break;
        case 4: fast_gaussian_blur<T,4,P>(in, out, w, h, c, sigma); break;
        case 5: fast_gaussian_blur<T,5,P>(in, out, w, h, c, sigma); break;
        case 6: fast_gaussian_blur<T,6,P>(in, out, w, h, c, sigma); break;
        case 7: fast_gaussian_blur<T,7,P>(in, out, w, h, c, sigma); break;
        case 8: fast_gaussian_blur<T,8,P>(in, out, w, h, c, sigma); break;
        case 9: fast_gaussian_blur<T,9,P>(in, out, w, h, c, sigma); break;
        case 10: fast_gaussian_blur<T,10,P>(in, out, w, h, c, sigma); break;
        default: printf("fast_gaussian_blur with %d passes is not supported yet. Add a specific case if possible or fall back to the generic version.\n", n); break;
    }
}

template<typename T>
void fast_gaussian_blur(
    T *& in,
    T *& out,
    const int w,
    const int h,
    const int c,
    const float sigma,
    const uint32_t n = 3,
    const Border p = kExtend)
{
    switch(p)
    {
        case kExtend:       fast_gaussian_blur<T, kExtend>       (in, out, w, h, c, sigma, n); break;
        case kMirror:       fast_gaussian_blur<T, kMirror>       (in, out, w, h, c, sigma, n); break;
        case kKernelCrop:   fast_gaussian_blur<T, kKernelCrop>   (in, out, w, h, c, sigma, n); break;
        case kWrap:         fast_gaussian_blur<T, kWrap>         (in, out, w, h, c, sigma, n); break;
    }
}